// Name : Abdulhamid Siad
// Date : 14/11/26
namespace DriveShield_WebServer
{
    public class Program
    {
        public static void Main(string[] args)
        {
            var builder = WebApplication.CreateBuilder(args);
            // FOR CORS issue, webpage runs on a different port than the server
            builder.Services.AddCors();
            // mqtt listener is off, data comes from Phalpreet's AWS api now
            // builder.Services.AddHostedService<MqttListener>();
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

            // passes the dashboard's request on to Phalpreet's api
            // the token stays here on the server, the browser never sees it
            app.MapGet("/Records", async (int? limit, string? cursor) =>
            {
                using HttpClient http = new HttpClient();
                http.DefaultRequestHeaders.Add("Authorization", "Bearer " + apiToken);

                string url = apiUrl + "/devices/driveshield-001/records?limit=" + (limit ?? 50);
                if (!string.IsNullOrEmpty(cursor))
                    url += "&cursor=" + Uri.EscapeDataString(cursor);

                // passes AWS's answer on, even errors, instead of crashing the server
                HttpResponseMessage res = await http.GetAsync(url);
                string json = await res.Content.ReadAsStringAsync();
                return Results.Content(json, "application/json", statusCode: (int)res.StatusCode);
            });

            app.Run();
        }
    }
}