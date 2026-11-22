// Name : Abdulhamid Siad
// Date : 19/11/26
// talks to Phalpreet's AWS api and turns his records into simple objects the pages can use
// every page loads this file after config.js

// what each event type number means, from the STM32 firmware
const EVENT_TYPES = {
    1: { key: "RAPID_ACCEL", label: "Rapid accel", color: "#6D4BC2" }
    // 2: { key: "HARSH_BRAKE", label: "Harsh brake", color: "#C0362C" },
    // 3: { key: "SHARP_CORNER", label: "Sharp corner", color: "#B7791F" }
};

// name of the url option for the next page
const CURSOR_PARAM = "cursor";

// gets one page of records from my server (which gets them from AWS), newest first
// gives back { items: [...], nextCursor: "..." or null }
async function getRecords(limit, cursor) {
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
        peakG: r.peak_accel_mm_s2 / 9806.65                     // mm/s2 to g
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