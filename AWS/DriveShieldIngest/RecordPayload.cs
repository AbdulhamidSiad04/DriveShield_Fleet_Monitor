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
    }
}
