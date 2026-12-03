// Name : Abdulhamid Siad
// Date : 22/11/26
// (durationText, positionText and eventDetail are in api.js)
// live page, shows where the vehicle is right now, its latest readings and the current trip
// loads the whole trip once, then asks the server for the newest records every 2 seconds

const REFRESH_MS = 1000;           // how often it asks for new data
const OFFLINE_AFTER_MS = 10000;    // no new reading for this long = offline
const RECORDS_PER_CHECK = 20;      // newest records it grabs each refresh
const EDMONTON = [53.5461, -113.4938];

// the current trip, newest first, filled by loadCurrentTrip() then added to every refresh
let trip = { readings: [], events: [] };

// ---------- map setup ----------
const map = L.map("map").setView(EDMONTON, 13);
L.tileLayer("https://{s}.tile.openstreetmap.org/{z}/{x}/{y}.png", {
    maxZoom: 19,
    attribution: "&copy; OpenStreetMap"
}).addTo(map);

// route line of the whole trip
const trail = L.polyline([], { color: "#2C5A82", weight: 5 }).addTo(map);

// the vehicle marker, only added to the map once there is a gps position
const marker = L.circleMarker(EDMONTON, {
    radius: 9, color: "#FFFFFF", weight: 3, fillColor: "#2C5A82", fillOpacity: 1
});

// event pins go in their own layer so they can be cleared and redrawn each time
const eventLayer = L.layerGroup().addTo(map);

// follow checkbox, keeps the map centered on the vehicle
let follow = true;
document.getElementById("follow").addEventListener("change", e => follow = e.target.checked);

// ---------- small helpers ----------

// puts text in an element by its id
function setText(id, text) {
    document.getElementById(id).textContent = text;
}

// turns a time difference into "12 s ago", "5 min ago", "3 days ago"
function timeAgo(ms) {
    const s = Math.round(ms / 1000);
    if (s < 60) return s + " s ago";
    const m = Math.round(s / 60);
    if (m < 60) return m + " min ago";
    const h = Math.round(m / 60);
    if (h < 24) return h + " h ago";
    const d = Math.round(h / 24);
    return d + (d === 1 ? " day ago" : " days ago");
}

// shows just the time if its from today, otherwise the date too
function whenText(date) {
    const today = date.toDateString() === new Date().toDateString();
    return today ? date.toLocaleTimeString() : date.toLocaleString();
}

// updates the live / offline / error pill at the top
function setStatus(kind, text) {
    // the demo is never live, so it says so instead of "Offline, last seen X days ago"
    if (DEMO && kind !== "error") {
        kind = "offline";
        text = "Recorded data";
    }
    const el = document.getElementById("status");
    el.className = "status " + kind;
    el.textContent = text;
}

// ---------- keeping the trip up to date ----------

// adds the newest records onto the trip, skips ones it already has
// if the new readings come more than 5 min after the trip's last one, a new trip starts
function addToTrip(readings, events) {
    const knownReadings = new Set(trip.readings.map(r => r.id));
    const newReadings = readings.filter(r => !knownReadings.has(r.id));

    if (newReadings.length > 0) {
        const lastKnown = trip.readings[0];
        const oldestNew = newReadings[newReadings.length - 1];
        if (lastKnown && oldestNew.time - lastKnown.time > TRIP_GAP_MS)
            trip = { readings: [], events: [] };        // car was off, new trip

        trip.readings = newReadings.concat(trip.readings);
    }

    const knownEvents = new Set(trip.events.map(e => e.id));
    const newEvents = events.filter(e => !knownEvents.has(e.id));
    trip.events = newEvents.concat(trip.events);
}

// ---------- main loop ----------

// runs once when the page opens, loads the whole trip then starts the 1 s refresh
async function start() {
    setStatus("offline", "Loading trip...");
    try {
        trip = await loadCurrentTrip();
        showAll();
    } catch (err) {
        setStatus("error", "Can't reach server");
        console.log(err);
    }
    loop();
}

// waits for each refresh to finish before starting the next, so slow answers don't pile up
async function loop() {
    await refresh();
    setTimeout(loop, REFRESH_MS);
}

// asks for the newest records, adds them to the trip and updates the page
async function refresh() {
    try {
        const page = await getRecords(RECORDS_PER_CHECK);
        const { readings, events } = splitRecords(page.items);
        addToTrip(readings, events);
        showAll();
    } catch (err) {
        // server not running or AWS not answering
        setStatus("error", "Can't reach server");
        console.log(err);
    }
}

// updates every part of the page from the trip
function showAll() {
    showReadings(trip.readings);
    showTrip(trip.readings, trip.events);
    showEvents(trip.events);
}

// shows the newest reading and draws the route line
function showReadings(readings) {
    if (readings.length === 0) {
        setStatus("offline", "No data yet");
        return;
    }

    // newest first, so [0] is the latest reading
    const latest = readings[0];
    const age = Date.now() - latest.time.getTime();

    if (age < OFFLINE_AFTER_MS)
        setStatus("live", "Live · updated " + timeAgo(age));
    else
        setStatus("offline", "Offline · last seen " + timeAgo(age));

    // numbers on the right
    setText("speed", latest.speed);
    setText("rpm", latest.rpm.toLocaleString());
    setText("coolant", latest.coolant + " °C");
    setText("lastTime", whenText(latest.time));
    setText("position", positionText(latest.position));

    const gps = document.getElementById("gps");
    if (latest.position) {
        gps.textContent = "Fix" + (latest.accuracyM !== null ? " · ±" + latest.accuracyM + " m" : "");
        gps.className = "good";
    } else {
        gps.textContent = "No fix";
        gps.className = "bad";
    }

    // route line of the whole trip, oldest to newest, only readings that had gps
    const points = readings
        .filter(r => r.position)
        .reverse()
        .map(r => [r.position.lat, r.position.lng]);
    trail.setLatLngs(points);

    // marker goes on the newest reading that has gps
    const lastFix = readings.find(r => r.position);
    if (lastFix) {
        const spot = [lastFix.position.lat, lastFix.position.lng];
        marker.setLatLng(spot);
        if (!map.hasLayer(marker)) {
            marker.addTo(map);
            map.setView(spot, 16);          // first fix, zooms in on it
        } else if (follow) {
            map.panTo(spot);
        }
    }

    // note on the map when the latest reading has no gps
    document.getElementById("noGps").hidden = latest.position !== null;
}

// fills in the "This trip" card
function showTrip(readings, events) {
    if (readings.length === 0)
        return;

    const newest = readings[0];
    const oldest = readings[readings.length - 1];
    const live = Date.now() - newest.time.getTime() < OFFLINE_AFTER_MS;

    setText("tripTitle", live ? "This trip" : "Last trip");
    setText("tripStart", "started " + whenText(oldest.time));
    setText("tripDuration", durationText(newest.time - oldest.time));
    setText("tripDistance", distanceKm(readings).toFixed(1) + " km");
    setText("tripEvents", events.length);
    setText("tripScore", tripScore(events));
}

// shows the trip's events in the list and as pins on the map
function showEvents(events) {
    const list = document.getElementById("eventList");
    list.innerHTML = "";
    eventLayer.clearLayers();

    if (events.length === 0) {
        list.innerHTML = '<li class="empty">No events this trip</li>';
        return;
    }

    for (const ev of events) {
        const detail = eventDetail(ev);

        // one row in the list, built with textContent so nothing weird gets run as html
        const li = document.createElement("li");

        const time = document.createElement("span");
        time.className = "time mono";
        time.textContent = ev.time.toLocaleTimeString();

        const chip = document.createElement("span");
        chip.className = "chip " + ev.type;
        chip.textContent = ev.label;

        const text = document.createElement("span");
        text.className = "detail";
        text.textContent = detail;

        const where = document.createElement("span");
        where.className = "where mono";
        where.textContent = positionText(ev.position);

        li.append(time, chip, text, where);
        list.append(li);

        // pin on the map, only if the event had gps
        if (ev.position) {
            L.circleMarker([ev.position.lat, ev.position.lng], {
                radius: 8, color: "#FFFFFF", weight: 3, fillColor: ev.color, fillOpacity: 1
            })
                .bindPopup("<b>" + ev.label + "</b> · " + ev.time.toLocaleTimeString() + "<br>" +
                    detail + "<br>" + positionText(ev.position))
                .addTo(eventLayer);
        }
    }
}

start();