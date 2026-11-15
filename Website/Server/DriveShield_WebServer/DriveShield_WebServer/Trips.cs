// Name : Abdulhamid Siad
// Date : 14/11/26
namespace DriveShield_WebServer
{
    public static class Trips
    {
        // finds which trip a reading or event belongs to, or starts a new trip
        // a reading fits a trip if its within 5 min of the trips start or end
        // so if the car was off for more than 5 min the next reading starts a new trip
        // EndedAt = time of the last reading so far
        public static int GetOrStartTrip(string vehicleId, DateTime time)
        {
            var p = new Dictionary<string, object?>
            {
                { "@vehicleId", vehicleId },
                { "@time", time }
            };

            string findQuery = "SELECT TOP 1 TripId FROM Trips WHERE VehicleId = @vehicleId " +
                "AND @time BETWEEN DATEADD(minute, -5, StartedAt) AND DATEADD(minute, 5, EndedAt) " +
                "ORDER BY StartedAt DESC";
            object? found = Db.RunScalar(findQuery, p);

            if (found != null)
            {
                int tripId = Convert.ToInt32(found);
                // stretches the trip if this reading is before the start or after the end
                // (sd card backlog can show up out of order)
                string stretchQuery = "UPDATE Trips SET " +
                    "StartedAt = CASE WHEN @time < StartedAt THEN @time ELSE StartedAt END, " +
                    "EndedAt = CASE WHEN @time > EndedAt THEN @time ELSE EndedAt END " +
                    "WHERE TripId = @tripId";
                p.Add("@tripId", tripId);
                Db.RunNonQuery(stretchQuery, p);
                return tripId;
            }

            // no trip fits, starts a new one and gets back its TripId
            string newQuery = "INSERT INTO Trips (VehicleId, StartedAt, EndedAt) OUTPUT INSERTED.TripId " +
                              "VALUES (@vehicleId, @time, @time)";
            int newTripId = Convert.ToInt32(Db.RunScalar(newQuery, p));
            Console.WriteLine($"Started new trip {newTripId} for {vehicleId}");
            return newTripId;
        }
    }
}