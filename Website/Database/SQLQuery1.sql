USE asiad2_DriveShield;
GO

-- clears the fake test data, real readings only from now on
DELETE FROM Events;
DELETE FROM Samples;
DELETE FROM Trips;
DELETE FROM Vehicles;

-- restarts the auto numbering at 1
DBCC CHECKIDENT ('Trips', RESEED, 0);
DBCC CHECKIDENT ('Samples', RESEED, 0);
GO

-- recordId for each reading
ALTER TABLE Samples ADD RecordId VARCHAR(100) NULL;
GO

-- no two readings can have the same RecordId, blocks duplicates
CREATE UNIQUE INDEX UX_Samples_RecordId ON Samples(RecordId) WHERE RecordId IS NOT NULL;
GO