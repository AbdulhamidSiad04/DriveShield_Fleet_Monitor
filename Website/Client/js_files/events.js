// Name : Abdulhamid Siad
// Date : 22/11/26
// events page, lists every event from the recent records with buttons to filter by type
// each event links to the trips page, opened on that trip at that moment
// (loadRecentRecords, eventDetail, positionText etc are in api.js)

const EVENT_PAGES = 30;      // 30 x 100 = last 3000 records, same as the trips page

let allEvents = [];          // newest first
let filter = "ALL";          // which type is showing

function setText(id, text) {
    document.getElementById(id).textContent = text;
}

// runs once when the page opens
async function start() {
    try {
        const { events } = await loadRecentRecords(EVENT_PAGES, count => {
            setText("listNote", "Loading events... checked " + count + " readings");
        });
        allEvents = events.sort((a, b) => b.time - a.time);
        showFilters();
        showRows();
    } catch (err) {
        setText("listNote", "Can't reach server");
        console.log(err);
    }
}

// one button per event type with how many there are, plus "All events"
function showFilters() {
    const box = document.getElementById("filters");
    box.innerHTML = "";

    // types that actually showed up, so unknown type numbers still get a button
    const types = [{ key: "ALL", label: "All events", color: "#4A5868" }];
    for (const ev of allEvents) {
        if (!types.some(t => t.key === ev.type))
            types.push({ key: ev.type, label: ev.label, color: ev.color });
    }

    for (const t of types) {
        const count = t.key === "ALL" ? allEvents.length : allEvents.filter(e => e.type === t.key).length;

        const btn = document.createElement("button");
        btn.type = "button";
        btn.className = "filter" + (filter === t.key ? " on" : "");
        btn.setAttribute("aria-pressed", filter === t.key ? "true" : "false");

        const dot = document.createElement("span");
        dot.className = "dot";
        dot.style.background = t.color;

        const label = document.createElement("span");
        label.textContent = t.label;

        const num = document.createElement("span");
        num.className = "mono";
        num.textContent = count;

        btn.append(dot, label, num);
        btn.addEventListener("click", () => {
            filter = t.key;
            showFilters();
            showRows();
        });
        box.append(btn);
    }
}

// fills the table with the events that match the filter
function showRows() {
    const body = document.getElementById("eventRows");
    body.innerHTML = "";

    const shown = filter === "ALL" ? allEvents : allEvents.filter(e => e.type === filter);
    setText("listNote", shown.length === 0
        ? "No events in the recent records"
        : shown.length + (shown.length === 1 ? " event" : " events"));

    for (const ev of shown) {
        const tr = document.createElement("tr");

        const when = document.createElement("td");
        when.className = "mono nowrap";
        when.textContent = ev.time.toLocaleDateString(undefined, { month: "short", day: "numeric" }) + " · " + ev.time.toLocaleTimeString();

        const type = document.createElement("td");
        const chip = document.createElement("span");
        chip.className = "chip " + ev.type;
        chip.textContent = ev.label;
        type.append(chip);

        const detail = document.createElement("td");
        detail.textContent = eventDetail(ev);

        const where = document.createElement("td");
        where.className = "mono nowrap muted";
        where.textContent = positionText(ev.position);

        // link to the trips page, the time tells it which trip and where to put the replay
        const linkCell = document.createElement("td");
        linkCell.className = "right";
        const link = document.createElement("a");
        link.href = "trips.html?at=" + ev.time.getTime();
        link.className = "nowrap";
        link.textContent = "Show on trip";
        linkCell.append(link);

        tr.append(when, type, detail, where, linkCell);
        body.append(tr);
    }
}

start();
