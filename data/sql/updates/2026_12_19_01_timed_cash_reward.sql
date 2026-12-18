-- =============================================================================
-- IrineCore — Timed Cash Reward System (DNMembership + SQL Server Agent)
-- =============================================================================
-- Automatically distributes Cash to accounts on a configurable schedule
-- (default: 1,000 Cash every 1 hour = 3,600 seconds), executed natively by
-- SQL Server Agent (MSSQL_AGENT_ENABLED=true on Linux Docker, or SQL Server
-- Agent service on Windows Standard / Enterprise / Developer Editions).
--
-- Features:
--   * Easy timing customization in hours and/or seconds via P_SetTimedCashRewardConfig
--   * Easy cash amount customization and OnlineOnly toggle
--   * Safe against double-payout via transaction-scoped sp_getapplock
--   * Automatically registers the SQL Server Agent job "IrineCore - Timed Cash Reward"
--     (ticks every 10 seconds; payouts only run once IntervalSeconds has elapsed)
--
-- Quick Examples:
--   -- 1,000 Cash every 1 hour (default):
--   EXEC DNMembership.dbo.P_SetTimedCashRewardConfig @intHours = 1, @intSeconds = 0, @intCashAmount = 1000;
--
--   -- 500 Cash every 15 minutes (900 seconds), online accounts only:
--   EXEC DNMembership.dbo.P_SetTimedCashRewardConfig @intHours = 0, @intSeconds = 900, @intCashAmount = 500, @bitOnlineOnly = 1;
--
--   -- 250 Cash every 30 seconds (great for testing):
--   EXEC DNMembership.dbo.P_SetTimedCashRewardConfig @intHours = 0, @intSeconds = 30, @intCashAmount = 250;
--
--   -- Trigger an immediate manual payout right now:
--   EXEC DNMembership.dbo.P_DistributeTimedCashReward @bitForce = 1;
-- =============================================================================

USE [DNMembership];
GO

SET ANSI_NULLS ON;
GO
SET QUOTED_IDENTIFIER ON;
GO

IF OBJECT_ID(N'dbo.TimedCashRewardConfig', N'U') IS NULL
BEGIN
    CREATE TABLE dbo.TimedCashRewardConfig (
        ConfigID        TINYINT      NOT NULL CONSTRAINT PK_TimedCashRewardConfig PRIMARY KEY
                                     CONSTRAINT CK_TimedCashRewardConfig_SingleRow CHECK (ConfigID = 1),
        Enabled         BIT          NOT NULL CONSTRAINT DF_TimedCashRewardConfig_Enabled DEFAULT (1),
        IntervalSeconds INT          NOT NULL CONSTRAINT DF_TimedCashRewardConfig_IntervalSeconds DEFAULT (3600)
                                     CONSTRAINT CK_TimedCashRewardConfig_IntervalSeconds CHECK (IntervalSeconds >= 10),
        CashAmount      INT          NOT NULL CONSTRAINT DF_TimedCashRewardConfig_CashAmount DEFAULT (1000)
                                     CONSTRAINT CK_TimedCashRewardConfig_CashAmount CHECK (CashAmount >= 0),
        OnlineOnly      BIT          NOT NULL CONSTRAINT DF_TimedCashRewardConfig_OnlineOnly DEFAULT (0),
        LastRunAt       DATETIME2(0) NULL,
        UpdatedAt       DATETIME2(0) NOT NULL CONSTRAINT DF_TimedCashRewardConfig_UpdatedAt DEFAULT (SYSUTCDATETIME())
    );

    INSERT INTO dbo.TimedCashRewardConfig (ConfigID, Enabled, IntervalSeconds, CashAmount, OnlineOnly, LastRunAt, UpdatedAt)
    VALUES (1, 1, 3600, 1000, 0, SYSUTCDATETIME(), SYSUTCDATETIME());
END
GO

IF OBJECT_ID(N'dbo.TimedCashRewardLog', N'U') IS NULL
BEGIN
    CREATE TABLE dbo.TimedCashRewardLog (
        LogID                BIGINT        IDENTITY(1, 1) NOT NULL CONSTRAINT PK_TimedCashRewardLog PRIMARY KEY,
        RunAt                DATETIME2(0)  NOT NULL CONSTRAINT DF_TimedCashRewardLog_RunAt DEFAULT (SYSUTCDATETIME()),
        IntervalSeconds      INT           NOT NULL,
        CashAmount           INT           NOT NULL,
        OnlineOnly           BIT           NOT NULL,
        AccountsRewarded     INT           NOT NULL,
        TotalCashDistributed BIGINT        NOT NULL,
        Note                 NVARCHAR(128) NULL
    );
END
GO

-- =============================================================================
-- dbo.P_SetTimedCashRewardConfig
-- Updates the timed cash reward interval (hours and/or seconds), cash amount,
-- enabled flag, and online-only filter.
-- =============================================================================
CREATE OR ALTER PROCEDURE dbo.P_SetTimedCashRewardConfig
      @intHours        INT = NULL
    , @intSeconds      INT = NULL
    , @intCashAmount   INT = NULL
    , @bitEnabled      BIT = NULL
    , @bitOnlineOnly   BIT = NULL
    , @bitSelectResult BIT = 1
AS
BEGIN
    SET NOCOUNT ON;
    SET ANSI_NULLS ON;
    SET QUOTED_IDENTIFIER ON;

    IF NOT EXISTS (SELECT 1 FROM dbo.TimedCashRewardConfig WHERE ConfigID = 1)
    BEGIN
        INSERT INTO dbo.TimedCashRewardConfig (ConfigID, Enabled, IntervalSeconds, CashAmount, OnlineOnly, LastRunAt, UpdatedAt)
        VALUES (1, 1, 3600, 1000, 0, SYSUTCDATETIME(), SYSUTCDATETIME());
    END

    DECLARE @intNewIntervalSeconds INT = NULL;
    IF (@intHours IS NOT NULL OR @intSeconds IS NOT NULL)
    BEGIN
        SET @intNewIntervalSeconds = (ISNULL(@intHours, 0) * 3600) + ISNULL(@intSeconds, 0);
        IF @intNewIntervalSeconds < 10
            SET @intNewIntervalSeconds = 10;
    END

    IF @intCashAmount IS NOT NULL AND @intCashAmount < 0
        SET @intCashAmount = 0;

    UPDATE dbo.TimedCashRewardConfig
    SET   Enabled         = COALESCE(@bitEnabled, Enabled)
        , IntervalSeconds = COALESCE(@intNewIntervalSeconds, IntervalSeconds)
        , CashAmount      = COALESCE(@intCashAmount, CashAmount)
        , OnlineOnly      = COALESCE(@bitOnlineOnly, OnlineOnly)
        , UpdatedAt       = SYSUTCDATETIME()
    WHERE ConfigID = 1;

    IF @bitSelectResult = 1
    BEGIN
        SELECT
              ConfigID
            , Enabled
            , IntervalSeconds
            , IntervalSeconds / 3600 AS IntervalHoursPart
            , IntervalSeconds % 3600 AS IntervalSecondsRemainder
            , CashAmount
            , OnlineOnly
            , LastRunAt
            , UpdatedAt
        FROM dbo.TimedCashRewardConfig
        WHERE ConfigID = 1;
    END

    RETURN 0;
END
GO

-- =============================================================================
-- dbo.P_DistributeTimedCashReward
-- Credits dbo.CashIncome (updating VIX_CashIncomeTotals & P_GetCashBalance)
-- when the configured interval has elapsed (or immediately when @bitForce = 1).
-- =============================================================================
CREATE OR ALTER PROCEDURE dbo.P_DistributeTimedCashReward
      @intCashAmountOverride      INT = NULL
    , @intIntervalSecondsOverride INT = NULL
    , @bitOnlineOnlyOverride      BIT = NULL
    , @bitForce                   BIT = 0
    , @intRewardedCount           INT = 0 OUTPUT
    , @intTotalCash               INT = 0 OUTPUT
AS
BEGIN
    SET NOCOUNT ON;
    SET XACT_ABORT ON;
    SET ANSI_NULLS ON;
    SET QUOTED_IDENTIFIER ON;

    SET @intRewardedCount = 0;
    SET @intTotalCash     = 0;

    DECLARE @bitEnabled          BIT;
    DECLARE @intIntervalSeconds  INT;
    DECLARE @intCashAmount       INT;
    DECLARE @bitOnlineOnly       BIT;
    DECLARE @dtLastRunAt         DATETIME2(0);
    DECLARE @dtNowUtc            DATETIME2(0) = SYSUTCDATETIME();
    DECLARE @intLockResult       INT;

    BEGIN TRY
        BEGIN TRANSACTION;

        EXEC @intLockResult = sp_getapplock
              @Resource    = N'IrineCore_TimedCashReward'
            , @LockMode    = 'Exclusive'
            , @LockOwner   = 'Transaction'
            , @LockTimeout = 0;

        IF @intLockResult < 0
        BEGIN
            ROLLBACK TRANSACTION;
            RETURN 0;
        END

        IF NOT EXISTS (SELECT 1 FROM dbo.TimedCashRewardConfig WHERE ConfigID = 1)
        BEGIN
            INSERT INTO dbo.TimedCashRewardConfig (ConfigID, Enabled, IntervalSeconds, CashAmount, OnlineOnly, LastRunAt, UpdatedAt)
            VALUES (1, 1, 3600, 1000, 0, @dtNowUtc, @dtNowUtc);
        END

        SELECT
              @bitEnabled         = Enabled
            , @intIntervalSeconds = COALESCE(@intIntervalSecondsOverride, IntervalSeconds)
            , @intCashAmount      = COALESCE(@intCashAmountOverride, CashAmount)
            , @bitOnlineOnly      = COALESCE(@bitOnlineOnlyOverride, OnlineOnly)
            , @dtLastRunAt        = LastRunAt
        FROM dbo.TimedCashRewardConfig WITH (UPDLOCK, HOLDLOCK)
        WHERE ConfigID = 1;

        IF @intIntervalSeconds < 10
            SET @intIntervalSeconds = 10;

        IF (@bitForce = 0 AND (@bitEnabled = 0 OR @intCashAmount <= 0))
        BEGIN
            COMMIT TRANSACTION;
            RETURN 0;
        END

        IF (@bitForce = 1 AND @intCashAmount <= 0)
        BEGIN
            COMMIT TRANSACTION;
            RETURN 0;
        END

        IF (@bitForce = 0 AND @dtLastRunAt IS NOT NULL AND DATEDIFF(SECOND, @dtLastRunAt, @dtNowUtc) < @intIntervalSeconds)
        BEGIN
            COMMIT TRANSACTION;
            RETURN 0;
        END

        DECLARE @nvcBatchKey NVARCHAR(128) =
            N'TIMED_REWARD_' + CONVERT(NVARCHAR(8), @dtNowUtc, 112) + N'_' + REPLACE(CONVERT(NVARCHAR(8), @dtNowUtc, 108), N':', N'');
        DECLARE @dtIncomeLocal DATETIME2(0) = GETDATE();

        IF @bitOnlineOnly = 1
        BEGIN
            INSERT INTO dbo.CashIncome (AccountID, CashIncomeCode, PGCode, PGKey, CashAmount, IncomeDate)
            SELECT DISTINCT a.AccountID, 2, 1, @nvcBatchKey, @intCashAmount, @dtIncomeLocal
            FROM dbo.Accounts AS a WITH (NOLOCK)
            INNER JOIN dbo.DNAuth AS d WITH (NOLOCK)
                ON d.AccountDBID = a.AccountID;
        END
        ELSE
        BEGIN
            INSERT INTO dbo.CashIncome (AccountID, CashIncomeCode, PGCode, PGKey, CashAmount, IncomeDate)
            SELECT a.AccountID, 2, 1, @nvcBatchKey, @intCashAmount, @dtIncomeLocal
            FROM dbo.Accounts AS a WITH (NOLOCK);
        END

        SET @intRewardedCount = @@ROWCOUNT;
        SET @intTotalCash     = @intRewardedCount * @intCashAmount;

        UPDATE dbo.TimedCashRewardConfig
        SET LastRunAt = @dtNowUtc
        WHERE ConfigID = 1;

        INSERT INTO dbo.TimedCashRewardLog (
            RunAt, IntervalSeconds, CashAmount, OnlineOnly, AccountsRewarded, TotalCashDistributed, Note
        )
        VALUES (
            @dtNowUtc,
            @intIntervalSeconds,
            @intCashAmount,
            @bitOnlineOnly,
            @intRewardedCount,
            CAST(@intRewardedCount AS BIGINT) * CAST(@intCashAmount AS BIGINT),
            CASE WHEN @bitForce = 1 THEN N'Manual/Forced payout' ELSE N'Scheduled SQL Agent payout' END
        );

        COMMIT TRANSACTION;
        RETURN 0;
    END TRY
    BEGIN CATCH
        IF XACT_STATE() <> 0
            ROLLBACK TRANSACTION;

        DECLARE @intErr INT = ERROR_NUMBER();
        RETURN CASE WHEN @intErr = 0 THEN 100 ELSE @intErr END;
    END CATCH
END
GO

IF DATABASE_PRINCIPAL_ID(N'AppServer') IS NOT NULL
BEGIN
    GRANT EXECUTE ON dbo.P_SetTimedCashRewardConfig TO [AppServer];
    GRANT EXECUTE ON dbo.P_DistributeTimedCashReward TO [AppServer];
END
GO

-- =============================================================================
-- Automatically register the SQL Server Agent job (when msdb Agent is available)
-- =============================================================================
IF DB_ID(N'msdb') IS NOT NULL AND OBJECT_ID(N'msdb.dbo.sp_add_job', N'P') IS NOT NULL
BEGIN
    BEGIN TRY
        DECLARE @jobName NVARCHAR(128) = N'IrineCore - Timed Cash Reward';
        DECLARE @jobId   UNIQUEIDENTIFIER = NULL;

        SELECT @jobId = job_id FROM msdb.dbo.sysjobs WHERE name = @jobName;
        IF @jobId IS NOT NULL
        BEGIN
            EXEC msdb.dbo.sp_delete_job @job_id = @jobId, @delete_unused_schedule = 1;
        END

        EXEC msdb.dbo.sp_add_job
              @job_name    = @jobName
            , @enabled     = 1
            , @description = N'Executes DNMembership.dbo.P_DistributeTimedCashReward every 10 seconds; actual payout interval (hours/seconds) and cash amount are controlled by DNMembership.dbo.TimedCashRewardConfig.';

        EXEC msdb.dbo.sp_add_jobstep
              @job_name      = @jobName
            , @step_name     = N'Distribute Timed Cash Reward'
            , @subsystem     = N'TSQL'
            , @database_name = N'DNMembership'
            , @command       = N'SET ANSI_NULLS ON; SET QUOTED_IDENTIFIER ON; EXEC dbo.P_DistributeTimedCashReward;';

        EXEC msdb.dbo.sp_add_jobschedule
              @job_name             = @jobName
            , @name                 = N'IrineCore Timed Cash Tick (Every 10s)'
            , @enabled              = 1
            , @freq_type            = 4   -- Daily
            , @freq_interval        = 1
            , @freq_subday_type     = 2   -- Seconds (allows both custom hours & seconds intervals!)
            , @freq_subday_interval = 10  -- Poll every 10s; payout fires only once IntervalSeconds elapses
            , @active_start_time    = 0;

        EXEC msdb.dbo.sp_add_jobserver
              @job_name    = @jobName
            , @server_name = N'(local)';
    END TRY
    BEGIN CATCH
        PRINT N'[IrineCore] Skipping SQL Server Agent job registration (Agent unavailable on this edition): ' + ERROR_MESSAGE();
    END CATCH
END
GO
