-- Run in REAPER. Each region is one mono spatial-audio asset for Mapwar.
local r = reaper
local folder = debug.getinfo(1, "S").source:sub(2):match("^(.*)[/\\]")
r.Main_OnCommand(40859, 0) -- New project tab
local project = r.EnumProjects(-1)

local function track(name)
  local i = r.CountTracks(project)
  r.InsertTrackAtIndex(i, true)
  local t = r.GetTrack(project, i)
  r.GetSetMediaTrackInfo_String(t, "P_NAME", name, true)
  return t
end

local function clip(t, name, time, length, offset, speed, gain, attack, release)
  local source = assert(r.PCM_Source_CreateFromFile(folder .. "/Foley/" .. name .. ".wav"))
  local item = r.AddMediaItemToTrack(t)
  local take = r.AddTakeToMediaItem(item)
  r.SetMediaItemTake_Source(take, source)
  r.GetSetMediaItemTakeInfo_String(take, "P_NAME", name, true)
  for k, v in pairs({D_POSITION=time, D_LENGTH=length, D_FADEINLEN=attack,
                     D_FADEOUTLEN=release, B_LOOPSRC=0, D_VOL=gain}) do
    r.SetMediaItemInfo_Value(item, k, v)
  end
  r.SetMediaItemTakeInfo_Value(take, "D_STARTOFFS", offset)
  r.SetMediaItemTakeInfo_Value(take, "D_PLAYRATE", speed)
  r.SetMediaItemTakeInfo_Value(take, "B_PPITCH", 0)
end

local function region(start, duration, name)
  r.AddProjectMarker2(project, true, start, start + duration, name, -1, 0)
end

local body = track("Body | four different foley takes")
local snap = track("Attack | bottle clasp")
local ring = track("Resonance | metal on concrete")
local coil = track("Pulse | ReaSynth")
local synth = r.TrackFX_AddByName(coil, "ReaSynth (Cockos)", false, -1)
assert(synth >= 0, "ReaSynth is required")
for index, value in pairs({[0]=0.0003, [1]=0.009, [4]=0.23, [5]=0.32,
                           [6]=0.009, [7]=0.13, [8]=0.70, [9]=0.18}) do
  r.TrackFX_SetParamNormalized(coil, synth, index, value)
end

local variants = {
  -- body rate, clasp offset/rate, resonator offset/rate, MIDI note
  {0.82, 0.129, 1.22, 0.014, 0.75, 55},
  {0.92, 0.000, 1.44, 0.141, 0.89, 57},
  {0.77, 0.131, 1.03, 0.243, 0.69, 54},
  {0.88, 0.004, 1.25, 0.139, 0.78, 56}
}
for i, v in ipairs(variants) do
  local s = (i - 1) * 0.6
  region(s, 0.32, i == 1 and "pulse_shot" or "pulse_shot_" .. i)
  clip(body, "body_" .. i, s, 0.26, 0, v[1], 0.91, 0.0003, 0.12)
  clip(snap, "clasp", s + 0.002, 0.055, v[2], v[3], 0.60, 0.0004, 0.015)
  clip(ring, "scrap", s + 0.011, 0.148, v[4], v[5], 0.35, 0.001, 0.085)
  local item = r.CreateNewMIDIItemInProj(coil, s, s + 0.28, false)
  local take = r.GetActiveTake(item)
  local function ppq(t) return r.MIDI_GetPPQPosFromProjTime(take, s + t) end
  r.MIDI_InsertNote(take, false, false, ppq(0.003), ppq(0.080), 0, v[6], 115, true)
  for _, bend in ipairs({{0.003,16383},{0.014,12600},{0.030,8100},{0.051,3700},{0.075,0}}) do
    r.MIDI_InsertCC(take, false, false, ppq(bend[1]), 224, 0, bend[2] % 128, math.floor(bend[2]/128))
  end
  r.MIDI_Sort(take)
end

local echo = track("Wall return | softened low-mid slap")
local eq = r.TrackFX_AddByName(echo, "ReaEQ (Cockos)", false, -1)
assert(eq >= 0, "ReaEQ is required")
r.TrackFX_SetEQParam(echo, eq, 0, 0, 0, 175, false)  -- high pass, Hz
r.TrackFX_SetEQParam(echo, eq, 5, 0, 0, 1750, false) -- low pass, Hz
region(2.4, 0.36, "pulse_reflection")
clip(echo, "body_3", 2.4, 0.34, 0.002, 0.62, 0.85, 0.009, 0.18)
clip(echo, "scrap", 2.414, 0.22, 0.125, 0.58, 0.36, 0.015, 0.15)

local hit = track("Surface hit | bright metal and grit")
region(3, 0.22, "pulse_impact")
clip(hit, "scrap", 3, 0.18, 0.136, 1.59, 0.94, 0.0006, 0.068)
clip(hit, "clasp", 3.019, 0.043, 0.003, 1.76, 0.24, 0.0005, 0.024)

for key, value in pairs({PROJECT_SRATE_USE=1, PROJECT_SRATE=48000, RENDER_SRATE=48000,
                         RENDER_CHANNELS=1, RENDER_SETTINGS=0, RENDER_BOUNDSFLAG=3,
                         RENDER_TAILFLAG=0, RENDER_NORMALIZE=5, RENDER_NORMALIZE_TARGET=0.79}) do
  r.GetSetProjectInfo(project, key, value, true)
end
r.GetSetProjectInfo_String(project, "RENDER_FORMAT", "ZXZhdxAAAA==", true) -- 16-bit PCM
r.GetSetProjectInfo_String(project, "RENDER_PATTERN", "$region", true)
r.GetSetProjectInfo_String(project, "RENDER_FILE", "../../Content/District", true)
r.UpdateArrange()
local path = folder .. "/Pulse.rpp"
r.Main_SaveProjectEx(project, path, 0)
-- Saving a new tab as a copy can leave absolute source paths in the RPP.
local file = assert(io.open(path, "rb"))
local contents = file:read("*a")
file:close()
contents = contents:gsub('FILE "[^"\r\n]*[/\\]Foley[/\\]([^"/\\]+%.wav)"', 'FILE "Foley/%1"')
file = assert(io.open(path, "wb"))
file:write(contents)
file:close()
