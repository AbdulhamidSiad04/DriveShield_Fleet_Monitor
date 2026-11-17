// Name : Abdulhamid Siad
// Date : 14/11/26
using Newtonsoft.Json.Linq;

namespace DriveShield_WebServer
{
    public static class Samples
    {
        // saves a telemetry message from mosquitto_pub tests (our own test format)
        // { "vehicleId": "DS001", "samples": [ { "recordedAt": "...", "speedKmh": 50, "engineRpm": 1800,
        //                                       "position": { "latitude": 53.546, "longitude": -113.4937, "fixValid": true } } ] }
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

                // only inserts if this trip doesnt already have a reading at this exact time
                string query = "IF NOT EXISTS (SELECT 1 FROM Samples WHERE TripId = @tripId AND RecordedAt = @recordedAt) " +
                               "INSERT INTO Samples (TripId, RecordedAt, SpeedKmh, EngineRpm, Latitude, Longitude, FixValid) " +
                               "VALUES (@tripId, @recordedAt, @speed, @rpm, @lat, @lng, @fixValid)";
                int rows = Db.RunNonQuery(query, new Dictionary<string, object?>
                {
                    { "@tripId", tripId },
                    { "@recordedAt", recordedAt },
                    { "@speed", (int)s["speedKmh"]! },
                    { "@rpm", (int)s["engineRpm"]! },
                    { "@lat", lat },
                    { "@lng", lng },
                    { "@fixValid", fixValid }
                });
                if (rows > 0)
                    count++;
            }
            Console.WriteLine($"Saved {count} samples for {vehicleId}");
        }

        // saves one reading from Phalpreet's AWS api
        // { "recordId": "...#9#1392", "deviceId": "driveshield-001", "utc": "2026-11-17T13:53:20Z", "utc_valid": 1,
        //   "speed_kmh": 90, "rpm": 100, "lat_e7": 536023566, "lon_e7": -1134847369, "position_valid": 1, ... }
        // lat_e7 / lon_e7 are degrees x 10,000,000 so they get divided back
        // gives back true if it got saved, false if it was already in the db
        public static bool SaveRecord(JObject r)
        {
            string recordId = (string)r["recordId"]!;
            string vehicleId = (string)r["deviceId"]!;

            // already have this reading, skips it
            object? existing = Db.RunScalar("SELECT 1 FROM Samples WHERE RecordId = @recordId",
                new Dictionary<string, object?> { { "@recordId", recordId } });
            if (existing != null)
                return false;

            Vehicles.AddIfMissing(vehicleId);

            // uses the gps time if its valid, otherwise the time AWS got it
            DateTime recordedAt;
            if ((int?)r["utc_valid"] == 1)
                recordedAt = (DateTime)r["utc"]!;
            else
                recordedAt = DateTimeOffset.FromUnixTimeMilliseconds((long)r["receivedAtMs"]!).UtcDateTime;

            int tripId = Trips.GetOrStartTrip(vehicleId, recordedAt);

            // gps, only keeps lat/lng if the position is valid
            bool fixValid = (int?)r["position_valid"] == 1;
            object? lat = null;
            object? lng = null;
            if (fixValid)
            {
                lat = (long)r["lat_e7"]! / 10000000m;
                lng = (long)r["lon_e7"]! / 10000000m;
            }

            string query = "INSERT INTO Samples (TripId, RecordedAt, SpeedKmh, EngineRpm, Latitude, Longitude, FixValid, RecordId) " +
                           "VALUES (@tripId, @recordedAt, @speed, @rpm, @lat, @lng, @fixValid, @recordId)";
            Db.RunNonQuery(query, new Dictionary<string, object?>
            {
                { "@tripId", tripId },
                { "@recordedAt", recordedAt },
                { "@speed", (int)r["speed_kmh"]! },
                { "@rpm", (int)r["rpm"]! },
                { "@lat", lat },
                { "@lng", lng },
                { "@fixValid", fixValid },
                { "@recordId", recordId }
            });
            return true;
        }
    }
}