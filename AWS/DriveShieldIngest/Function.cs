using System.Globalization;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using System.Text.RegularExpressions;
using Amazon.DynamoDBv2;
using Amazon.DynamoDBv2.Model;
using Amazon.IotData;
using Amazon.IotData.Model;
using Amazon.Lambda.Core;

// Convert the incoming Lambda event into System.Text.Json values.
[assembly: LambdaSerializer(
    typeof(Amazon.Lambda.Serialization.SystemTextJson.DefaultLambdaJsonSerializer))]

namespace DriveShieldIngest;

public sealed class Function
{
    // Reuse SDK clients across invocations handled by this Lambda instance.
    private readonly AmazonDynamoDBClient _database;
    private readonly AmazonIotDataClient _mqtt;
    private readonly string _table;
    private readonly string _allowedDevice;

    /// <summary>
    /// Initializes the ingestion function's configuration and AWS clients.
    /// Clients are retained for reuse across invocations handled by this
    /// function instance, reducing repeated connection setup.
    /// Authentication uses the Lambda execution role rather than hardcoded keys.
    /// </summary>
    /// <exception cref="InvalidOperationException">
    /// A required environment variable is missing or blank.
    /// </exception>
    public Function()
    {
        _table = RequiredSetting("TABLE_NAME");
        _allowedDevice = RequiredSetting("ALLOWED_DEVICE_ID");

        // SDK credentials come from the Lambda execution role.
        // No access keys belong in this source code.
        _database = new AmazonDynamoDBClient();

        _mqtt = new AmazonIotDataClient(new AmazonIotDataConfig
        {
            ServiceURL = "https://" + RequiredSetting("IOT_ENDPOINT"),
            AuthenticationRegion = RequiredSetting("AWS_REGION")
        });
    }

    /// <summary>
    /// Reads a required environment variable and rejects missing or blank values.
    /// Failing immediately prevents the function from attempting AWS operations
    /// with incomplete configuration.
    /// </summary>
    /// <param name="name">
    /// The exact, case-sensitive environment variable name.
    /// </param>
    /// <returns>
    /// The configured value without modification.
    /// </returns>
    private static string RequiredSetting(string name)
    {
        string? value = Environment.GetEnvironmentVariable(name);

        if (string.IsNullOrWhiteSpace(value))
        {
            throw new InvalidOperationException(
                $"Missing environment variable: {name}");
        }

        return value;
    }


    /// <summary>
    /// Processes one telemetry or driving-event record supplied by the IoT rule.
    /// Validates its identity and source topic, then conditionally stores it.
    /// If the record already exists, verifies its payload hash instead of
    /// overwriting the original data or receipt timestamp.
    ///
    /// Publishes the exact storage acknowledgement only after a successful
    /// write or verification of an identical existing record. Failures propagate
    /// to Lambda so unsuccessful processing is not reported as success.
    /// </summary>
    /// <param name="input">
    /// The IoT rule envelope containing deviceId, sourceTopic, and payload.
    /// Device identity and source topic must be derived from the MQTT topic
    /// by the trusted rule; payload contains the original device JSON.
    /// </param>
    /// <param name="context">
    /// The Lambda invocation context, used to write processing results to logs.
    /// </param>
    /// <returns>
    /// A task that completes after storage verification and ACK publication
    /// succeed. It does not return an HTTP response.
    /// </returns>
    /// <exception cref="InvalidOperationException">
    /// Record validation fails, reserved or duplicate properties are present,
    /// or an existing record lacks a matching payload hash.
    /// </exception>
    /// <remarks>
    /// Malformed fields and AWS service failures also propagate as exceptions.
    /// If storage succeeds but ACK publication fails, a later retry can verify
    /// the stored record and publish the ACK again without inserting a duplicate.
    /// </remarks>
    public async Task FunctionHandler(JsonElement input, ILambdaContext context)
    {
        /*
         * The IoT rule supplies this envelope:
         * {
         *   "deviceId": "...",       // obtained from the MQTT topic
         *   "sourceTopic": "...",    // obtained from the MQTT topic
         *   "payload": { ... }      // original device JSON
         * }
         *
         * This function is invoked by IoT, not by a public frontend API.
         */
        string device = input.GetProperty("deviceId").GetString() ?? "";
        string sourceTopic = input.GetProperty("sourceTopic").GetString() ?? "";
        JsonElement payload = input.GetProperty("payload");

        if (payload.ValueKind != JsonValueKind.Object)
        {
            throw new InvalidOperationException("Payload must be a JSON object.");
        }

        // Canonicalization also rejects duplicate property names recursively.
        string canonicalPayload = RecordPayload.Canonical(payload);

        string kind = payload.GetProperty("kind").GetString() ?? "";
        string installation =
            payload.GetProperty("installation_id").GetString() ?? "";

        uint boot = payload.GetProperty("boot_id").GetUInt32();
        uint sequence = payload.GetProperty("queue_seq").GetUInt32();

        // Validate identity before constructing a database key or ACK topic.
        if (device != _allowedDevice ||
            !Regex.IsMatch(device, @"\A[a-zA-Z0-9_-]+\z") ||
            !Regex.IsMatch(installation, @"\A[0-9a-f]{32}\z") ||
            boot == 0U ||
            sequence == 0U ||
            payload.GetProperty("schema").GetInt32() != 2)
        {
            throw new InvalidOperationException("Invalid record identity/schema.");
        }

        // Require the payload kind to agree with its actual source topic.
        string suffix = kind switch
        {
            "telemetry" => "telemetry",
            "event" => "events",
            _ => throw new InvalidOperationException("Unsupported record kind.")
        };

        if (sourceTopic != $"driveshield/{device}/{suffix}")
        {
            throw new InvalidOperationException("Record kind/topic mismatch.");
        }

        /*
         * Validate cornering before constructing or writing the database item.
         *
         * An invalid record throws here, so it cannot reach the storage ACK.
         * Valid cornering fields are preserved automatically by the existing
         * payload-to-DynamoDB conversion below.
         */
        RecordPayload.ValidateCornering(payload);

        // These attributes belong to ingestion, never to the device payload.
        foreach (string reserved in new[]
        {
            "deviceId", "recordId", "receivedAtMs", "sourceTopic", "payloadHash"
        })
        {
            if (payload.TryGetProperty(reserved, out _))
            {
                throw new InvalidOperationException(
                    $"Reserved payload property: {reserved}");
            }
        }

        // Match the STM32 key format exactly, independent of server culture.
        string recordId =
            installation + "#" +
            boot.ToString(CultureInfo.InvariantCulture) + "#" +
            sequence.ToString(CultureInfo.InvariantCulture);

        // The hash detects reuse of one identity with different record contents.
        string payloadHash = Convert.ToHexString(
            SHA256.HashData(Encoding.UTF8.GetBytes(canonicalPayload)))
            .ToLowerInvariant();

        // Keep telemetry/event fields flat for the existing frontend read API.
        var item = payload.EnumerateObject().ToDictionary(
            p => p.Name, p => RecordPayload.ToAttribute(p.Value));

        item["deviceId"] = new AttributeValue { S = device };
        item["recordId"] = new AttributeValue { S = recordId };
        item["sourceTopic"] = new AttributeValue { S = sourceTopic };
        item["payloadHash"] = new AttributeValue { S = payloadHash };

        // Store a Number so the existing receivedAtMs index remains compatible.
        item["receivedAtMs"] = new AttributeValue
        {
            N = DateTimeOffset.UtcNow.ToUnixTimeMilliseconds()
                .ToString(CultureInfo.InvariantCulture)
        };

        string outcome = "stored";

        try
        {
            /*
             * Insert only when this complete primary key does not exist.
             * Concurrent invocations cannot silently overwrite one another.
             */
            await _database.PutItemAsync(new PutItemRequest
            {
                TableName = _table,
                Item = item,
                ConditionExpression = "attribute_not_exists(#pk)",
                ExpressionAttributeNames = new Dictionary<string, string>
                {
                    ["#pk"] = "deviceId"
                }
            });
        }
        catch (ConditionalCheckFailedException)
        {
            /*
             * This identity already exists. Read the latest committed value
             * and verify that it represents the same immutable payload.
             */
            var existing = await _database.GetItemAsync(new GetItemRequest
            {
                TableName = _table,
                ConsistentRead = true,
                Key = new Dictionary<string, AttributeValue>
                {
                    ["deviceId"] = new AttributeValue { S = device },
                    ["recordId"] = new AttributeValue { S = recordId }
                }
            });

            if (existing.Item == null ||
                !existing.Item.TryGetValue("payloadHash", out var storedHash) ||
                storedHash.S != payloadHash)
            {
                // Do not ACK a conflicting record or an unverified legacy row.
                throw new InvalidOperationException(
                    $"Identity conflict or legacy row without matching hash: {recordId}");
            }

            // Preserve the original payload and original receivedAtMs.
            outcome = "duplicate verified";
        }

        /*
         * Only successful storage or a verified duplicate reaches this point.
         * Send plain ASCII with no JSON quotes, newline, or terminating NUL.
         */
        using var ack = new MemoryStream(
            Encoding.ASCII.GetBytes("DSACK1:" + recordId));

        await _mqtt.PublishAsync(new PublishRequest
        {
            Topic = $"driveshield/{device}/ack",
            Qos = 1,
            Retain = false,
            Payload = ack
        });

        /*
         * Publish failures propagate as invocation failures.
         * A retry can verify the existing record and send its ACK again.
         */
        context.Logger.LogInformation(
            $"{outcome}; ACK published; device={device}; record={recordId}");
    }
}