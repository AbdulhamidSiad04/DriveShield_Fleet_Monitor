// Name : Abdulhamid Siad
// Date : 14/11/26
using Newtonsoft.Json.Linq;

namespace DriveShield_WebServer
{
    public static class Events
    {
        // saves an events message, same layout as telemetry but with "events" instead of "samples"
        // { "vehicleId": "DS001", "events": [ { "eventId": "...", "type": "SHARP_CORNER", "recordedAt": "...",
        //                                      "position": {...}, "peakLateralMg": 520, "peakYawDps": 180, "durationMs": 640 } ] }
        // brake / accel events send speedChangeKmh instead of the imu fields
        public static void SaveEvents(string json)
        {
            JObject root = JObject.Parse(json);

            string vehicleId = (string)root["vehicleId"]!;
            Vehicles.AddIfMissing(vehicleId);

            foreach (JObject ev in root["events"]!)
            {
                string eventId = (string)ev["eventId"]!;
                try
                {
                    DateTime recordedAt = (DateTime)ev["recordedAt"]!;
                    int tripId = Trips.GetOrStartTrip(vehicleId, recordedAt);

                    // gps, only keeps lat/lng if the fix is good
                    object? lat = null;
                    object? lng = null;
                    JToken? pos = ev["position"];
                    if (pos != null && ((bool?)pos["fixValid"] ?? false))
                    {
                        lat = (decimal)pos["latitude"]!;
                        lng = (decimal)pos["longitude"]!;
                    }

                    // only inserts if this EventId isnt in there yet
                    // qos 1 can send the same message twice, this stops it saving twice
                    string query = "IF NOT EXISTS (SELECT 1 FROM Events WHERE EventId = @eventId) " +
                        "INSERT INTO Events (EventId, TripId, Type, RecordedAt, Latitude, Longitude, " +
                        "SpeedChangeKmh, PeakLateralMg, PeakYawDps, DurationMs) " +
                        "VALUES (@eventId, @tripId, @type, @recordedAt, @lat, @lng, " +
                        "@speedChange, @peakLateral, @peakYaw, @duration)";
                    int rows = Db.RunNonQuery(query, new Dictionary<string, object?>
                    {
                        { "@eventId", eventId },
                        { "@tripId", tripId },
                        { "@type", (string?)ev["type"] },
                        { "@recordedAt", recordedAt },
                        { "@lat", lat },
                        { "@lng", lng },
                        { "@speedChange", (int?)ev["speedChangeKmh"] },
                        { "@peakLateral", (int?)ev["peakLateralMg"] },
                        { "@peakYaw", (int?)ev["peakYawDps"] },
                        { "@duration", (int?)ev["durationMs"] }
                    });

                    if (rows > 0)
                        Console.WriteLine($"Saved event {eventId}");
                    else
                        Console.WriteLine($"Skipped duplicate event {eventId}");
                }
                catch (Exception ex)
                {
                    // one bad event (like a wrong type name) doesnt stop the rest from saving
                    Console.WriteLine($"Could not save event {eventId}: {ex.Message}");
                }
            }
        }
    }
}