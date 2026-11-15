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
            // starts the mqtt listener in the background with the server
            builder.Services.AddHostedService<MqttListener>();
            var app = builder.Build();

            app.UseCors(x => x.AllowAnyMethod()
                              .AllowAnyHeader()
                              .SetIsOriginAllowed(origin => true));
            app.UseDeveloperExceptionPage();

            // connection string comes from user secrets so the password doesnt end up on github
            Db.connStr = builder.Configuration.GetConnectionString("DriveShield")!;

            // gets all the vehicles, also tests that the server can talk to the db
            app.MapGet("/Vehicles", () =>
            {
                List<List<string>> data = Vehicles.GetVehicles();
                return new { data = data };
            });

            //// TEMP test for trips, will delete later
            //app.MapGet("/TestTrip", () =>
            //{
            //    int tripId = Trips.GetOrStartTrip("DS001", DateTime.UtcNow);
            //    return new { tripId = tripId };
            //});

            app.Run();
        }
    }
}
