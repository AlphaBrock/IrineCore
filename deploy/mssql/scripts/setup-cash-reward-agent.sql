-- =============================================================================
-- IrineCore — SQL Server Agent Job Setup for Timed Cash Rewards
-- =============================================================================
-- Creates or recreates the SQL Server Agent job "IrineCore - Timed Cash Reward"
-- that invokes DNMembership.dbo.P_DistributeTimedCashReward every 10 seconds.
--
-- The actual payout interval (hours and/or seconds), cash amount, enable flag,
-- and online-only filter are controlled live in DNMembership.dbo.TimedCashRewardConfig
-- without needing to modify or recreate this SQL Agent job:
--
--   -- Default (1,000 Cash every 1 hour):
--   EXEC DNMembership.dbo.P_SetTimedCashRewardConfig
--        @intHours = 1, @intSeconds = 0, @intCashAmount = 1000, @bitOnlineOnly = 0;
--
--   -- Example (500 Cash every 15 minutes / 900 seconds, online accounts only):
--   EXEC DNMembership.dbo.P_SetTimedCashRewardConfig
--        @intHours = 0, @intSeconds = 900, @intCashAmount = 500, @bitOnlineOnly = 1;
--
-- Prerequisite:
--   - Linux Docker: MSSQL_AGENT_ENABLED=true (enabled by default in docker-compose.yml)
--   - Windows SQL Server: Start the "SQL Server Agent" Windows service
--     (Developer / Standard / Enterprise Editions; not available in Express).
-- =============================================================================

USE [msdb];
GO

SET ANSI_NULLS ON;
GO
SET QUOTED_IDENTIFIER ON;
GO

DECLARE @jobName NVARCHAR(128) = N'IrineCore - Timed Cash Reward';
DECLARE @jobId   UNIQUEIDENTIFIER;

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
      @job_name               = @jobName
    , @name                   = N'IrineCore Timed Cash Tick (Every 10s)'
    , @enabled                = 1
    , @freq_type              = 4   -- Daily
    , @freq_interval          = 1
    , @freq_subday_type       = 2   -- Seconds (supports custom hours & seconds intervals)
    , @freq_subday_interval   = 10  -- Poll every 10s; payout fires only once IntervalSeconds elapses
    , @active_start_time      = 0;

EXEC msdb.dbo.sp_add_jobserver
      @job_name    = @jobName
    , @server_name = N'(local)';
GO
