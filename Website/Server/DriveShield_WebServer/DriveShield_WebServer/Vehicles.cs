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
    }
}