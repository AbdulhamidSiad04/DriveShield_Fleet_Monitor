// Name : Abdulhamid Siad
// Date : 19/11/26
// talks to my server (which gets the data from Phalpreet's AWS api)
// and turns his records into simple objects the pages can use
// every page loads this file after config.js

// type 1 is rapid acceleration, type 2 is harsh braking.
const EVENT_TYPES = {
    1: { key: "RAPID_ACCEL", label: "Rapid accel", color: "#6D4BC2" },
    2: { key: "HARSH_BRAKE", label: "Harsh brake", color: "#C0362C" },
    3: { key: "SHARP_CORNER", label: "Sharp corner", color: "#B7791F" }
};

const PAGE_SIZE = 100;               // most his api gives in one call (200 gets rejected)
const TRIP_GAP_MS = 5 * 60 * 1000;   // more than 5 min with no readings = new trip
const MAX_PAGES = 40;                // safety stop for the live trip, 40 x 100 = about 1 hour of driving

// gets one page of records from my server (which gets them from AWS), newest first
// gives back { items: [...], nextCursor: "..." or null }
async function getRecords(limit, cursor) {
    // demo mode reads the recorded file instead of the server
    if (DEMO)
        return demoRecords(limit, cursor);

    let url = CONFIG.baseUrl + "/Records?limit=" + limit;
    if (cursor)
        url += "&cursor=" + encodeURIComponent(cursor);

    const response = await fetch(url);
    if (!response.ok)
        throw new Error("Server error " + response.status);

    return await response.json();
}

// picks the time of a record, gps time if its valid, otherwise when AWS got it
function pickTime(utc, utcValid, receivedAtMs) {
    if (utcValid === 1 && utc)
        return new Date(utc);
    return new Date(receivedAtMs);
}

// turns a gps block into { lat, lng } or null if there is no fix
// lat_e7 / lon_e7 are degrees x 10,000,000
function pickPosition(p) {
    if (!p || p.position_valid !== 1)
        return null;
    return { lat: p.lat_e7 / 10000000, lng: p.lon_e7 / 10000000 };
}

// turns one telemetry record into a reading
function toReading(r) {
    return {
        id: r.recordId,
        time: pickTime(r.utc, r.utc_valid, r.receivedAtMs),
        speed: r.speed_kmh,
        rpm: r.rpm,
        coolant: r.coolant_c,
        position: pickPosition(r),                              // null if no gps fix
        accuracyM: r.hacc_mm ? Math.round(r.hacc_mm / 1000) : null
    };
}

// turns one event record into an event
// uses the "confirmed" point, thats when the STM32 decided it was an event
function toEvent(r) {
    const info = EVENT_TYPES[r.type] || { key: "UNKNOWN", label: "Event type " + r.type, color: "#4A5868" };
    const c = r.confirmed || r.start || {};
    return {
        id: r.recordId,
        type: info.key,
        label: info.label,
        color: info.color,
        time: pickTime(c.utc, c.utc_valid, r.receivedAtMs),
        position: pickPosition(c),                              // null if no gps fix, so no pin
        startSpeed: r.start_speed_kmh,
        endSpeed: r.end_speed_kmh,
        speedChange: r.end_speed_kmh - r.start_speed_kmh,       // + for accel, - for brake
        durationS: r.duration_ms / 1000,
        //firmware averages this over 1 s and its negative for braking, so it shows as "about 0.58 g" either way
        peakG: Math.abs(r.peak_accel_mm_s2) / 9806.65,          // mm/s2 to g
        // sharp corner only, from the imu
        lateralG: r.peak_lateral_mg / 1000,                     // mg to g
        yawDps: r.peak_yaw_mdps / 1000,                         // mdps to degrees per second
    };
}

// splits a page of records into readings and events
function splitRecords(items) {
    const readings = [];
    const events = [];
    for (const r of items) {
        if (r.kind === "telemetry")
            readings.push(toReading(r));
        else if (r.kind === "event")
            events.push(toEvent(r));
    }
    return { readings, events };
}

// one line for an event, like "+60 km/h in 3.8 s (from 50 to 110 km/h) · about 0.58 g"
function eventDetail(ev) {
    // corners have no speed change, they show the imu numbers instead
    if (ev.type === "SHARP_CORNER")
        return ev.lateralG.toFixed(2) + " g lateral · " + Math.round(ev.yawDps) + " °/s for " + ev.durationS.toFixed(1) + " s";
    const sign = ev.speedChange > 0 ? "+" : "";
    return sign + ev.speedChange + " km/h in " + ev.durationS.toFixed(1) + " s (from " +
        ev.startSpeed + " to " + ev.endSpeed + " km/h) · about " + ev.peakG.toFixed(2) + " g";
}

// ---------- trips ----------

// loads the newest trip by flipping back page by page until it finds a gap of more than 5 min
// gives back { readings, events } newest first
async function loadCurrentTrip() {
    let readings = [];
    let events = [];
    let cursor = null;

    for (let pageNum = 0; pageNum < MAX_PAGES; pageNum++) {
        const page = await getRecords(PAGE_SIZE, cursor);
        const split = splitRecords(page.items);
        events = events.concat(split.events);

        // checks each reading against the newer one before it for the gap
        for (const r of split.readings) {
            const newer = readings[readings.length - 1];
            if (newer && newer.time - r.time > TRIP_GAP_MS)
                return keepTripEvents(readings, events);   // found where the trip started
            readings.push(r);
        }

        if (!page.nextCursor)
            break;                                          // no older records left
        cursor = page.nextCursor;
    }
    return keepTripEvents(readings, events);
}

// only keeps the events that happened during the trip
function keepTripEvents(readings, events) {
    if (readings.length === 0)
        return { readings, events: [] };
    const start = readings[readings.length - 1].time;
    return { readings, events: events.filter(e => e.time >= start) };
}

// loads the last few pages of records, for the trips and events pages
// onProgress gets called after each page with how many readings so far
async function loadRecentRecords(maxPages, onProgress) {
    let readings = [];
    let events = [];
    let cursor = null;

    for (let pageNum = 0; pageNum < maxPages; pageNum++) {
        const page = await getRecords(PAGE_SIZE, cursor);
        const split = splitRecords(page.items);
        readings = readings.concat(split.readings);
        events = events.concat(split.events);
        if (onProgress)
            onProgress(readings.length);

        if (!page.nextCursor)
            break;
        cursor = page.nextCursor;
    }
    return { readings, events };
}

// splits readings into trips, a gap of more than 5 min starts a new trip
// gives back trips newest first, each trip has its readings oldest first
function splitIntoTrips(readings, events) {
    const oldestFirst = readings.slice().sort((a, b) => a.time - b.time);

    const groups = [];
    let current = [];
    for (const r of oldestFirst) {
        const prev = current[current.length - 1];
        if (prev && r.time - prev.time > TRIP_GAP_MS) {
            groups.push(current);      // big gap, closes the old trip
            current = [];
        }
        current.push(r);
    }
    if (current.length > 0)
        groups.push(current);

    const trips = groups.map(rs => {
        const start = rs[0].time;
        const end = rs[rs.length - 1].time;
        // events that happened during the trip (1 min of slack at the end)
        const tripEvents = events
            .filter(e => e.time >= start && e.time - end <= 60000)
            .sort((a, b) => a.time - b.time);
        return { readings: rs, events: tripEvents, start: start, end: end };
    });

    return trips.reverse();            // newest trip first
}

// distance driven in km, from speed x time between readings
// uses speed instead of gps so it still works on the bench with no gps fix
function distanceKm(readings) {
    let total = 0;
    for (let i = 1; i < readings.length; i++) {
        const hours = Math.abs(readings[i - 1].time - readings[i].time) / 3600000;   // ms to hours
        if (hours > 5 / 3600)
            continue;                                       // skips gaps longer than 5 s
        total += readings[i].speed * hours;
    }
    return total;
}

// trip score, starts at 100 and loses 10 for every event, never below 0
function tripScore(events) {
    return Math.max(0, 100 - 10 * events.length);
}

// ---------- text helpers the pages share ----------

// turns a length of time into "45 s", "18 min", "1 h 05 min"
function durationText(ms) {
    const s = Math.round(ms / 1000);
    if (s < 60) return s + " s";
    const m = Math.floor(s / 60);
    if (m < 60) return m + " min";
    return Math.floor(m / 60) + " h " + String(m % 60).padStart(2, "0") + " min";
}

// "53.60236, -113.48474" or "No GPS fix (no satellite lock)"
function positionText(p) {
    if (!p) return "No GPS fix (no satellite lock)";
    return p.lat.toFixed(5) + ", " + p.lng.toFixed(5);
}

// "Nov 17 · 3:41 PM"
function shortWhen(date) {
    return date.toLocaleDateString(undefined, { month: "short", day: "numeric" }) + " · " +
        date.toLocaleTimeString(undefined, { hour: "numeric", minute: "2-digit" });
}

// ---------- demo mode ----------

let demoData = null;   // every recorded record, newest first, loaded once

// same answer as getRecords, but pages through demo-data.json
// the cursor is just how far into the file the last page ended
async function demoRecords(limit, cursor) {
    if (!demoData) {
        const response = await fetch("demo-data.json");
        if (!response.ok)
            throw new Error("demo-data.json missing");
        demoData = await response.json();
    }
    const start = Number(cursor) || 0;
    const end = start + limit;
    return {
        items: demoData.slice(start, end),
        nextCursor: end < demoData.length ? String(end) : null
    };
}

// banner at the top of every page so nobody thinks the demo is live
// the scripts load at the end of the body, so the body is already there
if (DEMO) {
    const banner = document.createElement("div");
    banner.className = "demo-banner";
    banner.textContent = "Demo: recorded data from a bench test on Nov 25, 2026. GPS location moved for privacy.";
    document.body.prepend(banner);
}