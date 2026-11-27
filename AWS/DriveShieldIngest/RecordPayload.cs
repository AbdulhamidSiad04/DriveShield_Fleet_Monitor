using System;
using System.Collections.Generic;
using System.Text;
using System.Text.Json;
using Amazon.DynamoDBv2.Model; 
namespace DriveShieldIngest
{
    /// <summary>
    /// Converts device JSON into deterministic text and DynamoDB attributes.
    /// </summary>
    internal static class RecordPayload
    {
        /// <summary>
        /// Converts a JSON value into a consistent text representationn for hashing.
        /// Objects properties are sorted, array order is preserved, and unnecessary 
        /// whitespace is removed. Duplicate object property names are rejected
        /// </summary>
        /// <param name="value"> The JSON value to normalize, including any nested objects or arrays.
        /// </param>
        /// <returns>Determinictic json text for comparing retransmitted record contents.
        /// </returns>
        public static string Canonical(JsonElement value)
        {
            switch (value.ValueKind)
            {
                case JsonValueKind.Object:
                {
                    var properties = value.EnumerateObject().ToArray();

                    // Duplicate property names make a message ambiguous.
                    if (properties.Select(p => p.Name)
                        .Distinct(StringComparer.Ordinal).Count()!= properties.Length)
                    {
                        throw new InvalidOperationException("Duplicate JSON property.");
                    }
                    // Sorting makes whitespace and property order irrelevant to hashing.
                    return "{" + string.Join(",",
                        properties.OrderBy(p => p.Name, StringComparer.Ordinal)
                            .Select(p =>
                                JsonSerializer.Serialize(p.Name) + ":" +
                                Canonical(p.Value))) + "}";
                }

                case JsonValueKind.Array:
                    // Array order is meaningful, so preserve it.
                    return "[" + string.Join(",",
                        value.EnumerateArray().Select(Canonical)) + "]";

                case JsonValueKind.String:
                    // Re-encode strings consistently, including escape sequences.
                    return JsonSerializer.Serialize(value.GetString());

                default:
                    // Preserve numbers, booleans, and null.
                    return value.GetRawText();
            }

        }

        /// <summary>
        /// Recursively converts a JSON value into a DynamoDB attribute while
        /// preserving its type. Objects become maps, arrays become lists,
        /// and scalar values retain their corresponding DynamoDB types.
        /// </summary>
        /// <param name="value">
        /// The JSON value to convert.
        /// </param>
        /// <returns>
        /// A DynamoDB attribute containing the converted value.
        /// </returns>
        public static AttributeValue ToAttribute(JsonElement value)
        {
            // Preserve JSON types instead of storing all values as strings.
            return value.ValueKind switch
            {
                JsonValueKind.Object => new AttributeValue
                {
                    M = value.EnumerateObject().ToDictionary(
                        p => p.Name, p => ToAttribute(p.Value))
                },

                JsonValueKind.Array => new AttributeValue
                {
                    L = value.EnumerateArray().Select(ToAttribute).ToList()
                },

                JsonValueKind.String => new AttributeValue
                {
                    S = value.GetString()!
                },

                JsonValueKind.Number => new AttributeValue
                {
                    N = value.GetRawText()
                },

                JsonValueKind.True => new AttributeValue { BOOL = true },
                JsonValueKind.False => new AttributeValue { BOOL = false },
                JsonValueKind.Null => new AttributeValue { NULL = true },

                _ => throw new InvalidOperationException("Unsupported JSON value.")
            };
        }

        /// <summary>
        /// Validate cornering format 2 before storage.
        /// Existing telemetry and other event types retain their current processing.
        /// Invalid cornering data throws, preventing storage and acknowledgement.
        /// </summary>
        public static void ValidateCornering(JsonElement payload)
        {
            // Telemetry does not contain cornering fields.
            if (payload.GetProperty("kind").GetString() != "event")
                return;

            // Event type 3 selects cornering.
            // Existing braking/acceleration records continue through their current path.
            if (payload.GetProperty("type").GetInt32() != 3)
                return;

            // Validate the format, units, enum values and calibration indicator.
            RequireInteger(payload, "format", 2, 2);
            RequireInteger(payload, "seq", 1, uint.MaxValue);

            RequireInteger(payload, "peak_lateral_mg", -16000, 16000);
            RequireInteger(payload, "peak_yaw_mdps", -500000, 500000);

            RequireInteger(payload, "speed_kmh", 0, 255);
            RequireInteger(payload, "speed_valid", 0, 1);
            RequireInteger(payload, "direction", 0, 2);

            // Preserve bench/injected records, but keep their origin explicit.
            // 0 = vehicle, 1 = bench, 2 = injected.
            RequireInteger(payload, "origin", 0, 2);

            RequireInteger(payload, "parameter_set", 1, uint.MaxValue);
            RequireInteger(payload, "calibration_valid", 1, 1);
            RequireInteger(payload, "quality", 0, 3);

            uint start = (uint)RequireInteger(
                payload, "start_ms", 0, uint.MaxValue);

            uint confirmed = (uint)RequireInteger(
                payload, "confirmed_ms", 0, uint.MaxValue);

            uint end = (uint)RequireInteger(
                payload, "end_ms", 0, uint.MaxValue);

            long duration = RequireInteger(
                payload, "duration_ms", 0, 60000);

            long qualified = RequireInteger(
                payload, "qualified_ms", 0, 60000);

            long reason = RequireInteger(
                payload, "end_reason", 0, 4);

            long truncated = RequireInteger(
                payload, "truncated", 0, 1);

            /*
             * STM32 milliseconds wrap at uint32 capacity.
             * Unsigned subtraction supports an event that crosses that wrap.
             *
             * Confirmation must occur within the event.
             * Qualified time cannot exceed total duration.
             * Gap, invalid-data and duration-limit endings are marked truncated.
             */
            if (unchecked(end - start) != duration ||
                unchecked(confirmed - start) > duration ||
                qualified > duration ||
                truncated != (reason >= 2 ? 1 : 0))
            {
                throw new InvalidOperationException(
                    "Inconsistent cornering timing/end reason.");
            }

            // Each location/time tag must belong to its corresponding event timestamp.
            ValidateCornerTag(payload.GetProperty("start"), start);
            ValidateCornerTag(payload.GetProperty("confirmed"), confirmed);
            ValidateCornerTag(payload.GetProperty("end"), end);
        }

        /// <summary>
        /// Read an integer JSON number within inclusive bounds.
        /// Reject missing fields, strings, fractions and out-of-range values.
        /// </summary>
        private static long RequireInteger(
            JsonElement value,
            string name,
            long minimum,
            long maximum)
        {
            if (value.ValueKind != JsonValueKind.Object ||
                !value.TryGetProperty(name, out var field) ||
                field.ValueKind != JsonValueKind.Number ||
                !field.TryGetInt64(out long number) ||
                number < minimum ||
                number > maximum)
            {
                throw new InvalidOperationException(
                    $"Invalid cornering field: {name}");
            }

            return number;
        }

        /// <summary>
        /// Validate a cornering event's UTC/location tag.
        /// Missing GPS or UTC is allowed when explicitly marked invalid.
        /// </summary>
        private static void ValidateCornerTag(
            JsonElement tag,
            uint expectedMs)
        {
            // Equal minimum/maximum requires the exact corresponding event timestamp.
            RequireInteger(tag, "at_ms", expectedMs, expectedMs);

            long utcValid = RequireInteger(tag, "utc_valid", 0, 1);
            RequireInteger(tag, "utc_age_ms", 0, uint.MaxValue);
            long utcStatus = RequireInteger(tag, "utc_status", 0, 3);

            // Coordinates use degrees multiplied by 10^7.
            RequireInteger(tag, "lat_e7", -900000000, 900000000);
            RequireInteger(tag, "lon_e7", -1800000000, 1800000000);

            RequireInteger(tag, "hacc_mm", 0, uint.MaxValue);
            RequireInteger(tag, "gps_age_ms", 0, uint.MaxValue);

            long positionValid = RequireInteger(tag, "position_valid", 0, 1);
            long positionStatus = RequireInteger(tag, "position_status", 0, 3);

            JsonElement utc = tag.GetProperty("utc");

            /*
             * The firmware emits JSON null when UTC is unavailable.
             * Otherwise require the calendar format emitted by RecordJson_Encode().
             */
            bool validUtc = utcValid == 0
                ? utc.ValueKind == JsonValueKind.Null
                : utc.ValueKind == JsonValueKind.String &&
                  DateTime.TryParseExact(
                      utc.GetString(),
                      "yyyy-MM-dd'T'HH:mm:ss'Z'",
                      System.Globalization.CultureInfo.InvariantCulture,
                      System.Globalization.DateTimeStyles.None,
                      out _);

            // Tag status 0 means TAG_OK and must agree with its validity flag.
            if (!validUtc ||
                (utcStatus == 0) != (utcValid == 1) ||
                (positionStatus == 0) != (positionValid == 1))
            {
                throw new InvalidOperationException(
                    "Inconsistent cornering tag validity.");
            }
        }
    }
}
