
--  asiad2_DriveShield database
-- Name : Abdulhamid Siad
--Date : 14/11/26


USE  asiad2_DriveShield;
GO

-- children first, because of the foreign keys
DROP TABLE IF EXISTS Events, Samples, Trips, Vehicles, Users;
GO

-- TABLES 

-- one row per device on the board
CREATE TABLE Vehicles (
    VehicleId   VARCHAR(20)  NOT NULL PRIMARY KEY,   -- e.g. DS001, same as vehicleId in the JSON
    Name        VARCHAR(50)  NOT NULL,
    DriverName  VARCHAR(50)  NULL,
    AlertEmail  VARCHAR(100) NULL,
    CreatedAt   DATETIME2    NOT NULL DEFAULT SYSUTCDATETIME()
);

-- the backend creates these (new trip after a 5+ min gap in recordedAt)
CREATE TABLE Trips (
    TripId      INT IDENTITY(1,1) PRIMARY KEY,
    VehicleId   VARCHAR(20)  NOT NULL REFERENCES Vehicles(VehicleId),
    StartedAt   DATETIME2    NOT NULL,
    EndedAt     DATETIME2    NULL,      -- null while the trip is still going
    DistanceKm  DECIMAL(7,2) NULL,
    Score       INT          NULL       -- 0-100, filled in when the trip ends
);

-- the every-second readings (telemetry topic)
CREATE TABLE Samples (
    SampleId    BIGINT IDENTITY(1,1) PRIMARY KEY,
    TripId      INT          NOT NULL REFERENCES Trips(TripId),
    RecordedAt  DATETIME2    NOT NULL,
    SpeedKmh    INT          NOT NULL,
    EngineRpm   INT          NOT NULL,
    Latitude    DECIMAL(9,6) NULL,
    Longitude   DECIMAL(9,6) NULL,
    FixValid    BIT          NOT NULL DEFAULT 0
);

-- only when something happens (events topic)
CREATE TABLE Events (
    EventId        VARCHAR(64)  NOT NULL PRIMARY KEY,  -- comes from the device, blocks duplicates
    TripId         INT          NOT NULL REFERENCES Trips(TripId),
    Type           VARCHAR(20)  NOT NULL
        CHECK (Type IN ('HARSH_BRAKE', 'RAPID_ACCEL', 'SHARP_CORNER', 'IDLE')),
    RecordedAt     DATETIME2    NOT NULL,
    Latitude       DECIMAL(9,6) NULL,
    Longitude      DECIMAL(9,6) NULL,
    SpeedChangeKmh INT NULL,   -- brake / accel
    PeakLateralMg  INT NULL,   -- cornering (IMU)
    PeakYawDps     INT NULL,   -- cornering (IMU)
    DurationMs     INT NULL    -- cornering / idle
);

-- the one manager login (the app fills this in, never a plain password)
CREATE TABLE Users (
    UserId       INT IDENTITY(1,1) PRIMARY KEY,
    Username     VARCHAR(50)  NOT NULL UNIQUE,
    PasswordHash VARCHAR(255) NOT NULL
);

-- makes "everything for this trip, in time order" fast
CREATE INDEX IX_Samples_Trip_Time ON Samples(TripId, RecordedAt);
CREATE INDEX IX_Events_Trip_Time  ON Events(TripId, RecordedAt);
GO

-- TEST DATA (Phalpreet's sample + one fake cornering event) 

INSERT INTO Vehicles (VehicleId, Name, DriverName)
VALUES ('DS001', 'Bench unit', 'Test Driver');

INSERT INTO Trips (VehicleId, StartedAt)
VALUES ('DS001', '2026-11-10T20:29:57');   -- becomes TripId 1

INSERT INTO Samples (TripId, RecordedAt, SpeedKmh, EngineRpm, Latitude, Longitude, FixValid) VALUES
(1, '2026-11-10T20:29:57', 50, 1800, 53.546000, -113.493700, 1),
(1, '2026-11-10T20:29:58', 52, 1850, 53.546100, -113.493800, 1);

INSERT INTO Events (EventId, TripId, Type, RecordedAt, Latitude, Longitude,
                    PeakLateralMg, PeakYawDps, DurationMs)
VALUES ('DS001-20261110203112-1', 1, 'SHARP_CORNER', '2026-11-10T20:31:12',
        53.547500, -113.495200, 520, 180, 640);
GO

--CHECK IT 
SELECT * FROM Vehicles;
SELECT * FROM Trips;
SELECT * FROM Samples;
SELECT * FROM Events;