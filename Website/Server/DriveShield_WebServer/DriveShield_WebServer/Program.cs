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
            // https://localhost:7125/Records?limit=100&kind=event
            app.MapGet("/Records", async (int? limit, string? cursor, string? kind) =>
            {
                using HttpClient http = new HttpClient();
                http.DefaultRequestHeaders.Add("Authorization", "Bearer " + apiToken);

                string url = apiUrl + "/devices/driveshield-001/records?limit=" + (limit ?? 50);
                if (!string.IsNullOrEmpty(cursor))
                    url += "&cursor=" + Uri.EscapeDataString(cursor);

                // "telemetry" or "event", leave it off to get both
                if (!string.IsNullOrEmpty(kind))
                    url += "&kind=" + Uri.EscapeDataString(kind);

                // passes AWS's answer on, even errors, instead of crashing the server
                HttpResponseMessage res = await http.GetAsync(url);
                string json = await res.Content.ReadAsStringAsync();
                return Results.Content(json, "application/json", statusCode: (int)res.StatusCode);
            });

            //https://localhost:7125/Events?pages=200
            // finds events by paging back through his api with the event filter
            // his api checks 100 records per page and filters after, so events can be many pages back
            // pages = how many pages to check, 30 x 100 = last 3000 records, about 50 min of board time
            app.MapGet("/Events", async (int? pages) =>
            {
                int maxPages = Math.Clamp(pages ?? 30, 1, 200);

                using HttpClient http = new HttpClient();
                http.DefaultRequestHeaders.Add("Authorization", "Bearer " + apiToken);

                JArray events = new JArray();
                string? cursor = null;
                int checkedPages = 0;

                while (checkedPages < maxPages)
                {
                    string url = apiUrl + "/devices/driveshield-001/records?limit=100&kind=event";
                    if (!string.IsNullOrEmpty(cursor))
                        url += "&cursor=" + Uri.EscapeDataString(cursor);

                    HttpResponseMessage res = await http.GetAsync(url);
                    string json = await res.Content.ReadAsStringAsync();

                    // if AWS gives an error, pass it on instead of crashing the server
                    if (!res.IsSuccessStatusCode)
                        return Results.Content(json, "application/json", statusCode: (int)res.StatusCode);

                    JObject page = JObject.Parse(json);
                    checkedPages++;

                    // keeps any events from this page
                    if (page["items"] is JArray items)
                        foreach (JToken item in items)
                            events.Add(item);

                    // no cursor means we reached the oldest record in the table
                    cursor = (string?)page["nextCursor"];
                    if (cursor == null)
                        break;
                }

                JObject result = new JObject
                {
                    ["deviceId"] = "driveshield-001",
                    ["count"] = events.Count,
                    ["pagesChecked"] = checkedPages,
                    ["reachedEnd"] = cursor == null,
                    ["items"] = events
                };
                return Results.Content(result.ToString(), "application/json");
            });
            app.Run();
        }
    }
}