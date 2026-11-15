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
        public static List<List<string>> RunQuery(string query, Dictionary<string, object>? parameters = null)
        {
            List<List<string>> returnData = new List<List<string>>();
            using (SqlConnection connection = new SqlConnection(connStr))
            {
                connection.Open();
                using (SqlCommand comm = new SqlCommand(query, connection))
                {
                    // adds the @ parameters if there is any, stops sql injection
                    if (parameters != null)
                    {
                        foreach (var p in parameters)
                            comm.Parameters.AddWithValue(p.Key, p.Value);
                    }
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
    }
}