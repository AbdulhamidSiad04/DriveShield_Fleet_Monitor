// Name : Abdulhamid Siad
// Date : 22/11/26
// trips page, lists the recent trips and shows the one you click on:
// route on the map, event pins, a replay and the speed chart
// (loadRecentRecords, splitIntoTrips, distanceKm, tripScore etc are in api.js)

const TRIP_PAGES = 100;            // TEMP 100 x 100 = last 10000 readings to find the gps trip, put back to 30 after
const REPLAY_STEP_MS = 100;        // replay moves every 100 ms
const REPLAY_SECONDS = 30;         // a whole trip replays in about 30 s no matter how long it was
const ACCENT = "#2C5A82";
const EDMONTON = [53.5461, -113.4938];

let trips = [];          // newest first
let current = null;      // the trip that is open
let replayIndex = 0;     // which reading the replay is on
let playTimer = null;

// ---------- map setup ----------
const map = L.map("map").setView(EDMONTON, 13);
L.tileLayer("https://{s}.tile.openstreetmap.org/{z}/{x}/{y}.png", {
    maxZoom: 19,
    attribution: "&copy; OpenStreetMap"
}).addTo(map);

// whole route faded, and the part the replay has already driven in full color
const routeAll = L.polyline([], { color: ACCENT, weight: 5, opacity: 0.35 }).addTo(map);
const routeDone = L.polyline([], { color: ACCENT, weight: 5 }).addTo(map);
const replayMarker = L.circleMarker(EDMONTON, {
    radius: 9, color: "#FFFFFF", weight: 3, fillColor: ACCENT, fillOpacity: 1
});
const eventLayer = L.layerGroup().addTo(map);

// ---------- speed chart setup (chart.js) ----------
// 3 lines: the speed, dots where events happened, and one dot for the replay position
const chart = new Chart(document.getElementById("speedChart"), {
    type: "line",
    data: {
        labels: [],
        datasets: [
            { label: "Speed", data: [], borderColor: ACCENT, borderWidth: 2, pointRadius: 0, tension: 0.2 },
            { label: "Events", data: [], showLine: false, pointRadius: 7, pointBackgroundColor: [], pointBorderColor: "#FFFFFF", pointBorderWidth: 2 },
            { label: "Replay", data: [], showLine: false, pointRadius: 6, pointBackgroundColor: "#1B2430" }
        ]
    },
    options: {
        animation: false,
        maintainAspectRatio: false,
        plugins: { legend: { display: false } },
        interaction: { mode: "index", intersect: false },
        scales: {
            x: { ticks: { maxTicksLimit: 8 } },
            y: { beginAtZero: true }
        }
    }
});

// ---------- small helpers ----------
function setText(id, text) {
    document.getElementById(id).textContent = text;
}

// ---------- loading ----------

// runs once when the page opens
async function start() {
    try {
        const { readings, events } = await loadRecentRecords(TRIP_PAGES, count => {
            setText("listNote", "Loading trips... " + count + " readings");
        });
        trips = splitIntoTrips(readings, events);

        if (trips.length === 0) {
            setText("listNote", "No trips yet");
            return;
        }
        setText("listNote", trips.length + (trips.length === 1 ? " trip" : " trips") + " in the last " + readings.length + " readings");
        showTripList();
        openFromLink();
    } catch (err) {
        setText("listNote", "Can't reach server");
        console.log(err);
    }
}

// opens the trip from the url, like trips.html?at=1794952576339 (from the events page)
// with no ?at= it just opens the newest trip
function openFromLink() {
    const at = Number(new URLSearchParams(window.location.search).get("at"));
    if (!at) {
        openTrip(0);
        return;
    }

    // finds the trip that time falls in (1 min of slack like splitIntoTrips)
    const index = trips.findIndex(t => at >= t.start.getTime() && at - t.end.getTime() <= 60000);
    if (index === -1) {
        openTrip(0);
        return;
    }
    openTrip(index);

    // parks the replay on that moment and zooms to the event if it had gps
    replayIndex = closestIndex(current.readings, new Date(at));
    showReplay();
    const ev = current.events.find(e => e.time.getTime() === at);
    if (ev && ev.position)
        map.setView([ev.position.lat, ev.position.lng], 17);
}

// ---------- trip list ----------

// builds one button per trip on the left
function showTripList() {
    const list = document.getElementById("tripList");
    list.innerHTML = "";

    trips.forEach((t, i) => {
        const li = document.createElement("li");
        const btn = document.createElement("button");
        btn.type = "button";
        btn.className = "trip-item";

        const top = document.createElement("span");
        top.className = "trip-item-top";
        const when = document.createElement("span");
        when.className = "trip-when";
        when.textContent = shortWhen(t.start);
        const score = document.createElement("span");
        score.className = "mono";
        score.textContent = tripScore(t.events);
        top.append(when, score);

        const meta = document.createElement("span");
        meta.className = "trip-meta";
        meta.textContent = durationText(t.end - t.start) + " · " + distanceKm(t.readings).toFixed(1) + " km · " +
            t.events.length + (t.events.length === 1 ? " event" : " events");

        btn.append(top, meta);
        btn.addEventListener("click", () => openTrip(i));
        li.append(btn);
        list.append(li);
    });
}

// highlights the open trip in the list
function markSelected(index) {
    document.querySelectorAll(".trip-item").forEach((btn, i) => {
        btn.classList.toggle("selected", i === index);
        btn.setAttribute("aria-pressed", i === index ? "true" : "false");
    });
}

// ---------- one trip ----------

// opens a trip: summary, map, pins, chart and replay
function openTrip(index) {
    stopReplay();
    current = trips[index];
    markSelected(index);

    const rs = current.readings;      // oldest first

    // summary at the top
    setText("tripTitle", current.start.toLocaleDateString(undefined, { weekday: "short", month: "short", day: "numeric" }) +
        " · " + current.start.toLocaleTimeString() + " – " + current.end.toLocaleTimeString());
    setText("sumDuration", durationText(current.end - current.start));
    setText("sumDistance", distanceKm(rs).toFixed(1) + " km");
    setText("sumMax", Math.max(...rs.map(r => r.speed)) + " km/h");
    setText("sumEvents", current.events.length);
    setText("sumScore", tripScore(current.events));

    // route on the map, only readings that had gps
    const points = rs.filter(r => r.position).map(r => [r.position.lat, r.position.lng]);
    routeAll.setLatLngs(points);
    document.getElementById("noGps").hidden = points.length > 0;
    if (points.length > 0)
        map.fitBounds(routeAll.getBounds(), { padding: [30, 30] });

    // event pins
    eventLayer.clearLayers();
    for (const ev of current.events) {
        if (!ev.position)
            continue;
        L.circleMarker([ev.position.lat, ev.position.lng], {
            radius: 8, color: "#FFFFFF", weight: 3, fillColor: ev.color, fillOpacity: 1
        })
            .bindPopup("<b>" + ev.label + "</b> · " + ev.time.toLocaleTimeString() + "<br>" +
                eventDetail(ev) + "<br>" + positionText(ev.position))
            .addTo(eventLayer);
    }

    // speed chart, events go on the reading closest in time to them
    chart.data.labels = rs.map(r => r.time.toLocaleTimeString());
    chart.data.datasets[0].data = rs.map(r => r.speed);

    const eventDots = rs.map(() => null);
    const eventColors = rs.map(() => "transparent");
    for (const ev of current.events) {
        const i = closestIndex(rs, ev.time);
        eventDots[i] = rs[i].speed;
        eventColors[i] = ev.color;
    }
    chart.data.datasets[1].data = eventDots;
    chart.data.datasets[1].pointBackgroundColor = eventColors;

    // replay starts at the end of the trip
    const slider = document.getElementById("slider");
    slider.max = rs.length - 1;
    replayIndex = rs.length - 1;
    showReplay();
}

// finds the reading closest in time to a moment
function closestIndex(readings, time) {
    let best = 0;
    for (let i = 1; i < readings.length; i++) {
        if (Math.abs(readings[i].time - time) < Math.abs(readings[best].time - time))
            best = i;
    }
    return best;
}

// ---------- replay ----------

// moves everything to the current replay spot
function showReplay() {
    const rs = current.readings;
    const r = rs[replayIndex];

    document.getElementById("slider").value = replayIndex;
    setText("replayTime", r.time.toLocaleTimeString());
    setText("replaySpeed", r.speed + " km/h");

    // route driven so far and the marker on the last gps spot up to here
    const driven = rs.slice(0, replayIndex + 1).filter(x => x.position);
    routeDone.setLatLngs(driven.map(x => [x.position.lat, x.position.lng]));
    if (driven.length > 0) {
        const p = driven[driven.length - 1].position;
        replayMarker.setLatLng([p.lat, p.lng]);
        if (!map.hasLayer(replayMarker))
            replayMarker.addTo(map);
    } else if (map.hasLayer(replayMarker)) {
        map.removeLayer(replayMarker);
    }

    // replay dot on the chart
    const dot = rs.map(() => null);
    dot[replayIndex] = r.speed;
    chart.data.datasets[2].data = dot;
    chart.update("none");
}

// play button, starts or pauses the replay
function togglePlay() {
    if (playTimer) {
        stopReplay();
        return;
    }
    const last = current.readings.length - 1;
    if (replayIndex >= last)
        replayIndex = 0;            // at the end, starts over

    // how many readings to jump each step so the whole trip takes about 30 s
    const step = Math.max(1, Math.round(last / (REPLAY_SECONDS * 1000 / REPLAY_STEP_MS)));

    setPlayIcon(true);
    playTimer = setInterval(() => {
        replayIndex = Math.min(last, replayIndex + step);
        showReplay();
        if (replayIndex >= last)
            stopReplay();
    }, REPLAY_STEP_MS);
}

function stopReplay() {
    clearInterval(playTimer);
    playTimer = null;
    setPlayIcon(false);
}

// swaps the play and pause icons
function setPlayIcon(playing) {
    document.getElementById("playIcon").hidden = playing;
    document.getElementById("pauseIcon").hidden = !playing;
    document.getElementById("playBtn").setAttribute("aria-label", playing ? "Pause replay" : "Play replay");
}

document.getElementById("playBtn").addEventListener("click", togglePlay);
document.getElementById("slider").addEventListener("input", e => {
    stopReplay();
    replayIndex = Number(e.target.value);
    showReplay();
});

start();
//getRecords(5).then(page => console.log(splitRecords(page.items)))