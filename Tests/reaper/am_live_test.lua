-- AM live test: two tracks with the same noise, B polarity-inverted, an AM Relay on each.
-- Waits for startup to settle, plays 12 s (master muted), renders offline, saves, quits.
-- Run through Tests/reaper/run_live_test.sh, which starts REAPER with an explicit empty
-- project (so no other project is opened) and AM_TEST_DIR set to a scratch folder.
local dir = os.getenv("AM_TEST_DIR") or "/tmp/am_live_test"
local logf = io.open(dir .. "/reaper_log.txt", "w")
local function log(...) local t = {} for i, v in ipairs({...}) do t[i] = tostring(v) end logf:write(table.concat(t, " ") .. "\n") logf:flush() end

local A, B
local function build()
  reaper.SetMediaTrackInfo_Value(reaper.GetMasterTrack(0), "B_MUTE", 1)
  reaper.InsertTrackAtIndex(0, false)
  reaper.InsertTrackAtIndex(1, false)
  A, B = reaper.GetTrack(0, 0), reaper.GetTrack(0, 1)
  reaper.GetSetMediaTrackInfo_String(A, "P_NAME", "Probe A", true)
  reaper.GetSetMediaTrackInfo_String(B, "P_NAME", "Probe B", true)

  for _, tr in ipairs({ A, B }) do
    reaper.SetOnlyTrackSelected(tr)
    reaper.SetEditCurPos(0, false, false)
    reaper.InsertMedia(dir .. "/noise.wav", 0)
  end

  reaper.SetMediaItemTakeInfo_Value(reaper.GetActiveTake(reaper.GetTrackMediaItem(B, 0)), "D_VOL", -1.0)   -- inverted
  reaper.TrackFX_AddByName(A, "ReaEQ", false, -1)    -- different FX load per track
  log("relayA", reaper.TrackFX_AddByName(A, "AM Relay", false, -1), "relayB", reaper.TrackFX_AddByName(B, "AM Relay", false, -1))

  reaper.GetSetProjectInfo_String(0, "RENDER_FILE", dir, true)
  reaper.GetSetProjectInfo_String(0, "RENDER_PATTERN", "render", true)
  reaper.GetSetProjectInfo(0, "RENDER_BOUNDSFLAG", 1, true)
  reaper.SetEditCurPos(0, false, false)
end

local phase, t0 = "settle", reaper.time_precise()

local function body()
  local t = reaper.time_precise() - t0
  if phase == "settle" and t > 3 then
    build(); log("built")
    phase, t0 = "relays", reaper.time_precise()
  elseif phase == "relays" and t > 2 then
    reaper.OnPlayButton(); log("play")
    phase, t0 = "play", reaper.time_precise()
  elseif phase == "play" and t > 12 then
    reaper.OnStopButton(); log("render start")
    reaper.Main_OnCommand(42230, 0)                    -- render (most recent settings), auto-close
    log("render done")
    phase, t0 = "done", reaper.time_precise()
  elseif phase == "done" and t > 3 then
    reaper.Main_SaveProjectEx(0, dir .. "/am_live_test.rpp", 0)
    log("quit")
    return false
  end
  return true
end

local function step()
  local ok, again = pcall(body)
  if not ok then log("ERROR: " .. tostring(again)) end
  if ok and again then reaper.defer(step) return end
  logf:close()
  reaper.Main_OnCommand(40004, 0)                      -- quit (project saved: no prompt)
end

reaper.defer(step)
