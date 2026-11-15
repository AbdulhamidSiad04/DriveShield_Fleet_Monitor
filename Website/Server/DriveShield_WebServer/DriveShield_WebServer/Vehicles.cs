// Name : Abdulhamid Siad
// Date : 14/11/26
using DriveShield_WebServer;

namespace DriveShield_WebServer
{
    public static class Vehicles
    {
        // gets all the vehicles for the vehicles page
        public static List<List<string>> GetVehicles()
        {
            string query = "SELECT VehicleId, Name, DriverName FROM Vehicles ORDER BY VehicleId";
            return Db.RunQuery(query);
        }

        // adds the vehicle if its not in the db yet, so a new device doesnt break the foreign key
        // name starts as the id, can be changed later on the vehicles page
        public static void AddIfMissing(string vehicleId)
        {
            string query = "IF NOT EXISTS (SELECT 1 FROM Vehicles WHERE VehicleId = @vehicleId) " +
                           "INSERT INTO Vehicles (VehicleId, Name) VALUES (@vehicleId, @vehicleId)";
            Db.RunNonQuery(query, new Dictionary<string, object?> { { "@vehicleId", vehicleId } });
        }
    }
}