// Name : Abdulhamid Siad
// Date : 14/11/26
using MQTTnet;

namespace DriveShield_WebServer
{
    // runs in the background when the server starts
    // its basically mosquitto_sub but inside the server
    public class MqttListener : BackgroundService
    {
        // same as -h 127.0.0.1 in the lab, 1883 is the default mqtt port
        const string brokerIp = "127.0.0.1";
        const int brokerPort = 1883;

        protected override async Task ExecuteAsync(CancellationToken stoppingToken)
        {
            // makes the mqtt client, like opening mosquitto_sub
            var mqttFactory = new MqttClientFactory();
            using var mqttClient = mqttFactory.CreateMqttClient();

            // connection settings
            var options = new MqttClientOptionsBuilder()
                .WithTcpServer(brokerIp, brokerPort)
                .WithClientId("driveshield-server")   // has to be unique on the broker
                .WithCleanSession(false)               // broker holds qos 1 messages for us if the server restarts
                .Build();
            
            // gets called every time a message comes in
            mqttClient.ApplicationMessageReceivedAsync += e =>
            {
                string topic = e.ApplicationMessage.Topic;
                string payload = e.ApplicationMessage.ConvertPayloadToString();
                Console.WriteLine($"MQTT got message on {topic}");
                try
                {
                    if (topic.EndsWith("/telemetry"))
                        Samples.SaveTelemetry(payload);
                    else if (topic.EndsWith("/events"))
                        Events.SaveEvents(payload);
                }
                catch (Exception ex)
                {
                    // bad json or db problem, just prints it so the listener keeps running
                    Console.WriteLine($"MQTT error on {topic}: {ex.Message}");
                }
                return Task.CompletedTask;
            };

            // checks every 5 sec, connects again if mosquitto wasnt running or got closed
            while (!stoppingToken.IsCancellationRequested)
            {
                if (!mqttClient.IsConnected)
                {
                    try
                    {
                        await mqttClient.ConnectAsync(options, stoppingToken);

                        // + = any vehicle id (single level wildcard)
                        var telemetryTopic = mqttFactory.CreateTopicFilterBuilder()
                            .WithTopic("driveshield/+/telemetry").WithAtLeastOnceQoS();
                        var eventsTopic = mqttFactory.CreateTopicFilterBuilder()
                            .WithTopic("driveshield/+/events").WithAtLeastOnceQoS();
                        var subOptions = mqttFactory.CreateSubscribeOptionsBuilder()
                            .WithTopicFilter(telemetryTopic)
                            .WithTopicFilter(eventsTopic)
                            .Build();
                        await mqttClient.SubscribeAsync(subOptions, stoppingToken);

                        Console.WriteLine("MQTT connected, listening on driveshield/+/telemetry and driveshield/+/events");
                    }
                    catch (Exception ex)
                    {
                        Console.WriteLine($"MQTT cant reach the broker ({ex.Message}), trying again in 5 sec");
                    }
                }

                try
                {
                    await Task.Delay(5000, stoppingToken);
                }
                catch (TaskCanceledException)
                {
                    // server is shutting down
                }
            }
        }
    }
}