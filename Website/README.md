# Website

The DriveShield web dashboard and the small server it talks to.

| Folder | What it is |
|---|---|
| `Client` | The dashboard: plain HTML, CSS and JavaScript. |
| `Server/DriveShield_WebServer` | ASP.NET Core server that sits between the dashboard and the AWS API. |
| `pics` | Screenshots of the dashboard pages. |
| `Database`, `Mqtt` | Our first approach (see the end of this file). Not used now. |

## How the data flows

```
Board --> AWS (DynamoDB + read API) --> our server --> dashboard
```

The dashboard never calls AWS directly. It asks our server, and the server adds the API token before forwarding the request. That keeps the token out of browser code, and it avoids CORS problems with AWS.

## The pages

- **Live** (`index.html`): where the vehicle is now, speed, RPM, coolant, GPS status, the current trip and its events. Updates every 3 seconds.
- **Trips** (`trips.html`): recent trips with the route on a map, event pins, a replay slider and a speed chart.
- **Events** (`events.html`): every harsh brake and rapid acceleration, with filters and a link to the trip it happened in.

The shared code is in `js_files/api.js`: getting records from the server, splitting them into readings and events, and building trips. A gap of more than 5 minutes with no data starts a new trip. Each trip starts with a score of 100 and loses 10 per event.

Built with Leaflet and OpenStreetMap for the maps and Chart.js for the speed chart. All three load from the internet, so the dashboard needs a connection.

## Server endpoints

- `/Records`: newest records from AWS. Options: `limit` (1 to 100), `cursor` (next page), `kind` (`telemetry` or `event`).
- `/Events`: pages back through the records and returns only events. `pages` sets how far back it looks (default 30).

## Running it

1. The AWS API address and token aren't in this repo. Set them on your machine with .NET User Secrets, from the server project folder:
   ```
   dotnet user-secrets set "DriveShieldApi:BaseUrl" "https://YOUR-API-ID.execute-api.ca-central-1.amazonaws.com"
   dotnet user-secrets set "DriveShieldApi:Token" "YOUR-TOKEN"
   ```
2. Open `Server/DriveShield_WebServer/DriveShield_WebServer.slnx` in Visual Studio and press F5. It runs at `https://localhost:7125`.
3. Open the `Client` folder in VS Code and start `index.html` with Live Server.
4. **Live demo:** [driveshield.pages.dev](https://driveshield.pages.dev) (recorded data from a bench test, no setup needed)
## First approach (not used now)

The first version had the server listen to a local Mosquitto MQTT broker and save everything into a SQL Server database. `Database` has the SQL scripts, `Mqtt` has the broker and test messages, and `Db.cs`, `Trips.cs`, `Samples.cs`, `Events.cs`, `Vehicles.cs` and `MqttListener.cs` in the server are from that version. Once the board started sending to AWS, the server switched to reading from the AWS API instead, and the MQTT listener was turned off. The files are kept for reference.
