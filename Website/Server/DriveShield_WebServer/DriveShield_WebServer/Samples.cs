// Name : Abdulhamid Siad
// Date : 14/11/26
using Newtonsoft.Json.Linq;

namespace DriveShield_WebServer
{
    public static class Samples
    {
        // saves a telemetry message, same format Phalpreet sent
        // { "vehicleId": "DS001", "samples": [ { "recordedAt": "...", "speedKmh": 50, "engineRpm": 1800,
        //                                       "position": { "latitude": 53.546, "longitude": -113.4937, "fixValid": true } } ] }
        // engineLoadPct, coolantTempC and nextCursor get ignored, we dont store those
        public static void SaveTelemetry(string json)
        {
            JObject root = JObject.Parse(json);

            string vehicleId = (string)root["vehicleId"]!;
            Vehicles.AddIfMissing(vehicleId);

            int count = 0;
            foreach (JObject s in root["samples"]!)
            {
                DateTime recordedAt = (DateTime)s["recordedAt"]!;
                int tripId = Trips.GetOrStartTrip(vehicleId, recordedAt);

                // gps, only keeps lat/lng if the fix is good, otherwise they save as NULL
                object? lat = null;
                object? lng = null;
                bool fixValid = false;
                JToken? pos = s["position"];
                if (pos != null)
                {
                    fixValid = (bool?)pos["fixValid"] ?? false;
                    if (fixValid)
                    {
                        lat = (decimal)pos["latitude"]!;
                        lng = (decimal)pos["longitude"]!;
                    }
                }

                string query = "INSERT INTO Samples (TripId, RecordedAt, SpeedKmh, EngineRpm, Latitude, Longitude, FixValid) " +
                               "VALUES (@tripId, @recordedAt, @speed, @rpm, @lat, @lng, @fixValid)";
                Db.RunNonQuery(query, new Dictionary<string, object?>
                {
                    { "@tripId", tripId },
                    { "@recordedAt", recordedAt },
                    { "@speed", (int)s["speedKmh"]! },
                    { "@rpm", (int)s["engineRpm"]! },
                    { "@lat", lat },
                    { "@lng", lng },
                    { "@fixValid", fixValid }
                });
                count++;
            }
            Console.WriteLine($"Saved {count} samples for {vehicleId}");
        }
    }
}