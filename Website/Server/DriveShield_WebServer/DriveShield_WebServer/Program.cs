// Name : Abdulhamid Siad
// Date : 14/11/26
using Newtonsoft.Json.Linq;

namespace DriveShield_WebServer
{
    public class Program
    {
        public static void Main(string[] args)
        {
            var builder = WebApplication.CreateBuilder(args);
            // FOR CORS issue, webpage runs on a different port than the server
            builder.Services.AddCors();
            // starts the mqtt listener in the background with the server
            builder.Services.AddHostedService<MqttListener>();
            var app = builder.Build();

            app.UseCors(x => x.AllowAnyMethod()
                              .AllowAnyHeader()
                              .SetIsOriginAllowed(origin => true));
            app.UseDeveloperExceptionPage();

            // connection string comes from user secrets so the password doesnt end up on github
            Db.connStr = builder.Configuration.GetConnectionString("DriveShield")!;

            // Phalpreet's AWS api, from user secrets
            string apiUrl = builder.Configuration["DriveShieldApi:BaseUrl"]!;
            string apiToken = builder.Configuration["DriveShieldApi:Token"]!;

            // gets all the vehicles, also tests that the server can talk to the db
            app.MapGet("/Vehicles", () =>
            {
                List<List<string>> data = Vehicles.GetVehicles();
                return new { data = data };
            });

            // TEMP test, gets 5 readings from the api and saves them, delete after
            app.MapGet("/TestSync", async () =>
            {
                using HttpClient http = new HttpClient();
                http.DefaultRequestHeaders.Add("Authorization", "Bearer " + apiToken);
                string json = await http.GetStringAsync(apiUrl + "/devices/driveshield-001/records");

                JArray items = (JArray)JObject.Parse(json)["items"]!;
                int saved = 0;
                foreach (JObject r in items)
                {
                    if (Samples.SaveRecord(r))
                        saved++;
                }
                return new { got = items.Count, saved = saved };
            });

            app.Run();
        }
    }
}