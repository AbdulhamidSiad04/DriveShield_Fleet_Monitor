// Name : Abdulhamid Siad
// Date : 14/11/26
using Microsoft.Data.SqlClient;

namespace DriveShield_WebServer
{
    public static class Db
    {
        // gets set in Program.cs from user secrets
        public static string connStr = "";

        // runs a SELECT and gives back the ListListString format from class
        // returnData[0] = header row like ["VehicleId","Name","DriverName"]
        // returnData[1], returnData[2] ... = data rows like ["DS001","Bench unit","Test Driver"]
        public static List<List<string>> RunQuery(string query, Dictionary<string, object?>? parameters = null)
        {
            List<List<string>> returnData = new List<List<string>>();
            using (SqlConnection connection = new SqlConnection(connStr))
            {
                connection.Open();
                using (SqlCommand comm = new SqlCommand(query, connection))
                {
                    // adds the @ parameters if there is any, stops sql injection
                    AddParams(comm, parameters);
                    using (SqlDataReader reader = comm.ExecuteReader())
                    {
                        // header row
                        returnData.Add(new List<string>());
                        for (int i = 0; i < reader.FieldCount; i++)
                        {
                            returnData[0].Add(reader.GetName(i));
                        }
                        // data rows, NULL comes out as ""
                        while (reader.Read())
                        {
                            List<string> temp = new List<string>();
                            for (int i = 0; i < reader.FieldCount; i++)
                            {
                                temp.Add(reader[i].ToString() ?? "");
                            }
                            returnData.Add(temp);
                        }
                    }
                }
            }
            return returnData;
        }

        // for INSERT / UPDATE / DELETE, gives back how many rows got changed
        public static int RunNonQuery(string query, Dictionary<string, object?>? parameters = null)
        {
            using (SqlConnection connection = new SqlConnection(connStr))
            {
                connection.Open();
                using (SqlCommand comm = new SqlCommand(query, connection))
                {
                    AddParams(comm, parameters);
                    return comm.ExecuteNonQuery();
                }
            }
        }

        // for queries that give back one value, like a new TripId
        // gives back null if nothing was found
        public static object? RunScalar(string query, Dictionary<string, object?>? parameters = null)
        {
            using (SqlConnection connection = new SqlConnection(connStr))
            {
                connection.Open();
                using (SqlCommand comm = new SqlCommand(query, connection))
                {
                    AddParams(comm, parameters);
                    object? result = comm.ExecuteScalar();
                    if (result == DBNull.Value)
                        return null;
                    return result;
                }
            }
        }

        // adds the @ parameters, stops sql injection
        // null turns into DBNull so empty columns save as NULL
        static void AddParams(SqlCommand comm, Dictionary<string, object?>? parameters)
        {
            if (parameters == null)
                return;
            foreach (var p in parameters)
                comm.Parameters.AddWithValue(p.Key, p.Value ?? DBNull.Value);
        }
    }
}