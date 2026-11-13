using System;
using System.Collections.Generic;
using System.Linq;
using System.Text;
using System.Threading.Tasks;

namespace DriveShield
{
    public sealed class SpeedScenario
    {
        public string Name { get; }
        public double StartKmh { get; }
        public double EndKmh { get; } 
        public int RampDurationMs { get; }
        public int EcuUpdateMs {  get; }

        public const int InitialHoldMs = 2000;

        public SpeedScenario(string name, double startKmh, double endKmh, int rampDurationMs, int ecuUpdateMs)
        {
            if (!double.IsFinite(startKmh) ||
            startKmh < 0 || startKmh > 255)
            {
                throw new ArgumentOutOfRangeException(nameof(startKmh));
            }

            if (!double.IsFinite(endKmh) ||
                endKmh < 0 || endKmh > 255)
            {
                throw new ArgumentOutOfRangeException(nameof(endKmh));
            }

            if (rampDurationMs <= 0)
            {
                throw new ArgumentOutOfRangeException(nameof(rampDurationMs));
            }

            if (ecuUpdateMs <= 0)
            {
                throw new ArgumentOutOfRangeException(nameof(ecuUpdateMs));
            }

            Name = name;
            StartKmh = startKmh;
            EndKmh = endKmh;
            RampDurationMs = rampDurationMs;
            EcuUpdateMs = ecuUpdateMs;
        }


        /// <summary>
        /// Ideal speed at any elapsed time.
        /// </summary>
        /// <param name="elaspedMs"></param>
        /// <returns></returns>
        public double TrueSpeedAt(long elaspedMs)
        {
            double progress = Math.Clamp((elaspedMs - InitialHoldMs)/
                                         (double)RampDurationMs,0.0,1.0);
            
            return StartKmh + (EndKmh- StartKmh)*progress; 
        }


        /// <summary>
        /// Model a periodically refeshed ECU speed register
        /// 
        /// Example with EcuUpdateMs = 500:
        /// A request at 740 ms reads the value measured at 500ms.
        /// A request at 990 ms reads that same held value.
        /// </summary>
        /// <param name="elaspedMs"></param>
        /// <returns></returns>
        public long MeasurementTimeAt(long elaspedMs)
        {
            long time = Math.Max(0L, elaspedMs);
            return time - time % EcuUpdateMs;
        }
        public int ReportedSpeedAt(long elapsedMs)
        {
            double measuredSpeed =
                TrueSpeedAt(MeasurementTimeAt(elapsedMs));

            /*
             * Explicit simulation choice: truncate positive speed
             * to integer km/h. This is not a claim about every ECU's
             * internal rounding implementation.
             */
            return (int)Math.Floor(measuredSpeed);
        }
    }
}
