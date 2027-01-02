#!/usr/bin/env bash
# Emulator smoke gate (owner-approved 2027-01-01, docs/EMULATOR_GATE.md):
# install the x86_64 debug APK on a headless emulator, launch it,
# screenshot + logcat, and FAIL on crash/ANR/process death so a
# broken build is fixed internally (final-only delivery: Nam
# never tests intermediate builds). Emulator evidence never
# replaces real-device (Galaxy A32) Vulkan/FPS/thermal at final.
# Usage: emulator_smoke.sh <apk> <out-dir>
set -u
APK="${1:?apk path required}"
OUT="${2:?out dir required}"
PKG="com.astivale.citybuilder"
mkdir -p "$OUT"
SDK="${ANDROID_HOME:-${ANDROID_SDK_ROOT:-}}"
[ -n "$SDK" ] || { echo "FAIL ANDROID_HOME unset"; exit 1; }
ADB="$SDK/platform-tools/adb"
EMU="$SDK/emulator/emulator"
SDKMANAGER="$SDK/cmdline-tools/latest/bin/sdkmanager"
[ -x "$SDKMANAGER" ] || SDKMANAGER="$(find "$SDK/cmdline-tools" -name sdkmanager -type f 2>/dev/null | sort | tail -1)"
AVDMANAGER="$(dirname "$SDKMANAGER")/avdmanager"
[ -x "$SDKMANAGER" ] || { echo "FAIL sdkmanager not found under $SDK"; ls "$SDK"; exit 1; }
echo "sdk=$SDK sdkmanager=$SDKMANAGER"
AVD="astivale_smoke"
IMAGE="system-images;android-34;google_apis;x86_64"

echo "== install emulator + system image == $(date -u +%H:%M:%S)"
yes | "$SDKMANAGER" --licenses >/dev/null 2>&1 || true
timeout 600 "$SDKMANAGER" "platform-tools" "emulator" "$IMAGE" \
  >"$OUT/sdkmanager.log" 2>&1 || { tail -20 "$OUT/sdkmanager.log"; exit 1; }

echo "== create AVD =="
# CI evidence 2027-01-01 (run 53123202459): avdmanager and emulator
# disagreed on the AVD home, emulator exited "Unknown AVD name" and
# adb wait-for-device hung to the 25-min job timeout. Pin one home.
# AVD home OUTSIDE $OUT: the AVD dir is ~1.3 GB and $OUT is
# uploaded as evidence artifact (budget blowup 2027-01-01:
# emulator-smoke artifacts reached 2.6 GB, cap is 150 MB).
export ANDROID_AVD_HOME="$PWD/.emu-avd"
mkdir -p "$ANDROID_AVD_HOME"
echo no | "$AVDMANAGER" create avd \
  -n "$AVD" -k "$IMAGE" --force >"$OUT/avdmanager.log" 2>&1 \
  || { tail -20 "$OUT/avdmanager.log"; exit 1; }

[ -f "$ANDROID_AVD_HOME/$AVD.ini" ] || { echo "FAIL AVD ini missing"; ls -la "$ANDROID_AVD_HOME"; tail -20 "$OUT/avdmanager.log"; exit 1; }
echo "== boot emulator (headless, swiftshader) == $(date -u +%H:%M:%S)"
"$EMU" -avd "$AVD" -no-window -no-audio -no-boot-anim \
  -gpu swiftshader_indirect -accel on -memory 2048 -cores 2 \
  >"$OUT/emulator.log" 2>&1 &
EMU_PID=$!
cleanup() { "$ADB" emu kill >/dev/null 2>&1 || kill "$EMU_PID" 2>/dev/null || true; }
trap cleanup EXIT

timeout 180 "$ADB" wait-for-device || { echo "FAIL adb wait-for-device timeout"; tail -30 "$OUT/emulator.log"; exit 1; }
BOOTED=0
for _ in $(seq 1 90); do
  kill -0 "$EMU_PID" 2>/dev/null || { echo "FAIL emulator process died"; tail -30 "$OUT/emulator.log"; exit 1; }
  if [ "$("$ADB" shell getprop sys.boot_completed 2>/dev/null | tr -d '\r')" = "1" ]; then
    BOOTED=1; break
  fi
  sleep 4
done
[ "$BOOTED" = 1 ] || { echo "FAIL emulator did not boot"; tail -30 "$OUT/emulator.log"; exit 1; }
echo "emulator booted $(date -u +%H:%M:%S)"

echo "== install + launch =="
timeout 300 "$ADB" install -r "$APK" | tee "$OUT/install.log"
grep -q Success "$OUT/install.log" || { echo "FAIL adb install"; exit 1; }
"$ADB" logcat -c
"$ADB" shell am start -W -n "$PKG/.MainActivity" | tee "$OUT/launch.log"
grep -q "^Error" "$OUT/launch.log" && { echo "FAIL am start error"; exit 1; }
sleep 15
# Streak isolation (2027-01-02): first-launch screenshot is
# attract-orbit only (no cam gesture yet); comparing it with
# screenshot.png (after cam intent) isolates whether the
# left-edge streaks need the player camera. Host proofs so
# far: winding, instance bounds, no behind-eye/near corners
# under attract or default+pan cameras (min clip w 1205).
"$ADB" exec-out screencap -p > "$OUT/screenshot-first.png" || true
# ADR 0014 slice 2 persistence proof: first launch on a fresh
# install founds + saves generation 1; force-stop (process
# death) and relaunch must load it and save generation 2.
"$ADB" logcat -d > "$OUT/logcat-first.txt" || true
"$ADB" shell am force-stop "$PKG" || true
sleep 2
# ADR 0018: scripted player tool on relaunch (build 10 homes,
# district 0); native must accept, queue, and apply it in the
# live loop. Live tick lines prove the sim advances in real time.
"$ADB" shell am start -W -n "$PKG/.MainActivity" --ei tool 1 --ei district 0 --ei amount 10 --ei cell_x 5 --ei cell_z 7 --ei cam 1 --ei road_tool 21 --ei road_x0 2 --ei road_z0 20 --ei road_x1 12 --ei road_z1 20 | tee "$OUT/launch2.log"
grep -q "^Error" "$OUT/launch2.log" && { echo "FAIL am start (relaunch) error"; exit 1; }
sleep 15

PID="$("$ADB" shell pidof "$PKG" 2>/dev/null | tr -d '\r')"
"$ADB" exec-out screencap -p > "$OUT/screenshot.png" || true
"$ADB" logcat -d > "$OUT/logcat.txt" || true
# Streak isolation: ground-only (53201839842) CLEAN,
# instances-only (53203623378) streaked => instance draw
# at grazing attract pitch (~14 deg). Third launch is now
# steep camera (debug_draw 3, pitch 0.62 rad, same
# instances): clean => grazing aliasing/presentation fix,
# streaked => geometry/instance path bug.
"$ADB" shell am force-stop "$PKG" || true
sleep 2
"$ADB" shell am start -W -n "$PKG/.MainActivity" --ei debug_draw 3 | tee "$OUT/launch3.log"
sleep 10
"$ADB" exec-out screencap -p > "$OUT/screenshot-steep.png" || true
"$ADB" logcat -d > "$OUT/logcat-steep.txt" || true
# Fourth launch: fixed-yaw attract framing (debug_draw 4)
# for a reproducible streak screenshot at attract pitch.
"$ADB" shell am force-stop "$PKG" || true
sleep 2
"$ADB" shell am start -W -n "$PKG/.MainActivity" --ei debug_draw 4 | tee "$OUT/launch4.log"
sleep 10
"$ADB" exec-out screencap -p > "$OUT/screenshot-fixed.png" || true
"$ADB" logcat -d > "$OUT/logcat-fixed.txt" || true
# Launches 5-9 (debug_draw 5-9 streak isolation) retired
# 2027-01-02: single-instance shot proved the transform
# sound and streaks were density/framing. Keeping steep
# (3) + fixed attract (4) shots only saves ~1 min CI and
# ~2-3 MB artifact per run.
# Fifth launch: ADR 0026 slice 4b expansion proof. Each
# launch advances one startup month, so by now pop is past
# the 1000 gate for district 2 and treasury covers 50000;
# tool 23 must found it end-to-end (palette -> queue -> Sim)
# and the expansion line must advance to D3.
"$ADB" shell am force-stop "$PKG" || true
sleep 2
"$ADB" shell am start -W -n "$PKG/.MainActivity" --ei tool 23 | tee "$OUT/launch-expand.log"
grep -q "^Error" "$OUT/launch-expand.log" && { echo "FAIL am start (expansion) error"; exit 1; }
sleep 12
"$ADB" exec-out screencap -p > "$OUT/screenshot-expansion.png" || true
"$ADB" logcat -d > "$OUT/logcat-expansion.txt" || true
# Sixth launch: build in the newly founded district 2
# (ADR 0026 playability): placed homes tool must accept
# and apply in D2, proving palette->queue->Sim works
# beyond the founding pair, not just the guard.
"$ADB" shell am force-stop "$PKG" || true
sleep 2
"$ADB" shell am start -W -n "$PKG/.MainActivity" --ei tool 1 --ei district 2 --ei amount 10 --ei cell_x 5 --ei cell_z 7 --ei palette_district 2 | tee "$OUT/launch-d2build.log"
grep -q "^Error" "$OUT/launch-d2build.log" && { echo "FAIL am start (d2 build) error"; exit 1; }
sleep 12
"$ADB" exec-out screencap -p > "$OUT/screenshot-d2build.png" || true
"$ADB" logcat -d > "$OUT/logcat-d2build.txt" || true
# Seventh launch: ADR 0026 slice 6b seed proof. D2 has
# homes built/queued from the sixth launch, so seeding it
# must order the other six pieces (jobs/food/health/
# education/power/water) in one tap.
"$ADB" shell am force-stop "$PKG" || true
sleep 2
"$ADB" shell am start -W -n "$PKG/.MainActivity" --ei tool 24 --ei district 2 --ei palette_district 2 | tee "$OUT/launch-seed.log"
grep -q "^Error" "$OUT/launch-seed.log" && { echo "FAIL am start (seed) error"; exit 1; }
sleep 12
"$ADB" exec-out screencap -p > "$OUT/screenshot-seed.png" || true
"$ADB" logcat -d > "$OUT/logcat-seed.txt" || true
# Eighth launch: ADR 0024 slice 2 reset proof. new_city=1
# must clear the store in the live loop and re-found as
# generation 1 (city=reset), not load generation 5.
"$ADB" shell am force-stop "$PKG" || true
sleep 2
"$ADB" shell am start -W -n "$PKG/.MainActivity" --ei new_city 1 | tee "$OUT/launch5.log"
sleep 10
"$ADB" exec-out screencap -p > "$OUT/screenshot-reset.png" || true
"$ADB" logcat -d > "$OUT/logcat-reset.txt" || true
ls -l "$OUT"

FAIL=0
[ -n "$PID" ] || { echo "FAIL process not alive after launch (crash?)"; FAIL=1; }
[ -s "$OUT/screenshot.png" ] || { echo "FAIL screenshot empty"; FAIL=1; }
echo "== astivale/AndroidRuntime/DEBUG tag logcat =="
"$ADB" logcat -d -s astivale AndroidRuntime DEBUG libc > "$OUT/logcat-tags.txt" || true
cat "$OUT/logcat-tags.txt"
grep -q "astivale shell up" "$OUT/logcat.txt" \
  || { echo "FAIL native shell never came up"; FAIL=1; }
grep -q "astivale city=founded generation=1 saved=1" "$OUT/logcat-first.txt" \
  || { echo "FAIL first launch did not found+save city generation 1"; FAIL=1; }
# Slice 8az: first launch opens help once (onboarding).
grep -q "astivale help first-launch shown" "$OUT/logcat-first.txt" \
  || { echo "FAIL first-launch help not shown"; FAIL=1; }
# Slice 8ba: building drop shadows reach the scene.
grep -qE "shadows=[1-9][0-9][0-9]" "$OUT/logcat.txt" \
  || { echo "FAIL building shadows never reached scene"; FAIL=1; }
# Slice 8be: rooftop details reach the scene.
grep -qE "rooftops=[1-9]" "$OUT/logcat.txt" \
  || { echo "FAIL rooftop details never reached scene"; FAIL=1; }
# Slice 8bh: street lamps reach the scene.
grep -qE "lamps=[1-9]" "$OUT/logcat.txt" \
  || { echo "FAIL street lamps never reached scene"; FAIL=1; }
# Slice 8bj: parked cars reach the scene.
grep -qE "cars=[1-9]" "$OUT/logcat.txt" \
  || { echo "FAIL parked cars never reached scene"; FAIL=1; }
grep -q "astivale city=loaded generation=2 saved=1" "$OUT/logcat.txt" \
  || { echo "FAIL relaunch did not load persisted city generation 2"; FAIL=1; }
grep -q "astivale save self-check ok" "$OUT/logcat.txt" \
  || { echo "FAIL SQLite save self-check not ok on device"; FAIL=1; }
grep -q "astivale live tick=" "$OUT/logcat.txt" \
  || { echo "FAIL live sim loop never ticked"; FAIL=1; }
grep -q "astivale tool accepted tool=1 district=0 amount=10 cell=5,7" "$OUT/logcat.txt" \
  || { echo "FAIL scripted placed tool not accepted"; FAIL=1; }
grep -q "astivale camera gesture kind=0" "$OUT/logcat.txt" \
  || { echo "FAIL camera gesture not logged"; FAIL=1; }
grep -q "astivale pick district=" "$OUT/logcat.txt" \
  || { echo "FAIL district pick not logged"; FAIL=1; }
grep -q "astivale district info district=" "$OUT/logcat.txt" \
  || { echo "FAIL district pick not logged"; FAIL=1; }
grep -q "astivale road tool=21 district=0 2,20-12,20 accepted=1" "$OUT/logcat.txt" \
  || { echo "FAIL scripted road drag not accepted"; FAIL=1; }
grep -q "astivale tool applied count=2" "$OUT/logcat.txt" \
  || { echo "FAIL scripted player tools never applied"; FAIL=1; }
# Road drag must reach the renderer scene: founding cross
# 111 cells + scripted segment 11 cells = roads=122
# (verified in run 53229175949 logcat).
grep -q "roads=122" "$OUT/logcat.txt" \
  || { echo "FAIL scripted road segment never reached scene"; FAIL=1; }
grep -qE "astivale placement scene instances=[1-9]" "$OUT/logcat.txt" \
  || { echo "FAIL placed cell never reached renderer scene"; FAIL=1; }
# ADR 0025 B: aggregate projection must reach the scene
# (founding homes/jobs project hundreds of muted houses).
grep -qE "projected=[1-9][0-9][0-9]" "$OUT/logcat.txt" \
  || { echo "FAIL aggregate projection never reached scene"; FAIL=1; }
grep -q "astivale objective 1 (" "$OUT/logcat.txt" \
  || { echo "FAIL objective line never logged"; FAIL=1; }
grep -qE "astivale district info district=0 len=[1-9]" "$OUT/logcat.txt" \
  || { echo "FAIL district info empty at cam intent"; FAIL=1; }
grep -q "astivale debug draw mode=3" "$OUT/logcat-steep.txt" \
  || { echo "FAIL steep-camera debug launch not logged"; FAIL=1; }
[ -s "$OUT/screenshot-steep.png" ] \
  || { echo "FAIL steep screenshot empty"; FAIL=1; }
grep -q "astivale debug draw mode=4" "$OUT/logcat-fixed.txt" \
  || { echo "FAIL fixed-camera debug launch not logged"; FAIL=1; }
[ -s "$OUT/screenshot-fixed.png" ] \
  || { echo "FAIL fixed screenshot empty"; FAIL=1; }
# Third launch must load the generation-2 save (regression:
# read_generation chunk-count bug made it fall back).
grep -qE "astivale city=loaded generation=[0-9]+ saved=1" "$OUT/logcat-steep.txt" \
  || { echo "FAIL third launch did not load persisted city"; FAIL=1; }
grep -qE "astivale tool save generation=[0-9]+ districts=2" "$OUT/logcat.txt" \
  || { echo "FAIL player tools not persisted immediately"; FAIL=1; }
grep -q "astivale tool accepted tool=23 district=-1 amount=0" "$OUT/logcat-expansion.txt" \
  || { echo "FAIL expansion tool not accepted"; FAIL=1; }
grep -q "astivale district founding staged district=2 ok=1" "$OUT/logcat-expansion.txt" \
  || { echo "FAIL expansion founding not staged by sim thread"; FAIL=1; }
grep -q "astivale district founded count=3" "$OUT/logcat-expansion.txt" \
  || { echo "FAIL district 2 not founded end-to-end"; FAIL=1; }
grep -q "astivale expansion: next D3 need pop 2000" "$OUT/logcat-expansion.txt" \
  || { echo "FAIL expansion line did not advance to D3"; FAIL=1; }
# Slice 6d: after founding D2 the city can afford D3 but
# is below its pop gate, so the line must say grow by
# building, not just name the gap (slice 6c evidence).
grep -q "astivale expansion: next D3 need pop 2000.*hint=grow-build-homes+jobs" "$OUT/logcat-expansion.txt" \
  || { echo "FAIL expansion growth hint missing"; FAIL=1; }
[ -s "$OUT/screenshot-expansion.png" ] \
  || { echo "FAIL expansion screenshot empty"; FAIL=1; }
grep -q "astivale tool accepted tool=1 district=2 amount=10 cell=5,7" "$OUT/logcat-d2build.txt" \
  || { echo "FAIL build in district 2 not accepted"; FAIL=1; }
grep -qE "astivale tool applied count=[1-9]" "$OUT/logcat-d2build.txt" \
  || { echo "FAIL build in district 2 never applied"; FAIL=1; }
grep -qE "astivale district queued d=2 queued=[1-9]" "$OUT/logcat-d2build.txt" \
  || { echo "FAIL no construction queued in district 2"; FAIL=1; }
[ -s "$OUT/screenshot-d2build.png" ] \
  || { echo "FAIL d2 build screenshot empty"; FAIL=1; }
grep -q "astivale hud district d=2 info=D2 " "$OUT/logcat-d2build.txt" \
  || { echo "FAIL HUD selected-district info not D2"; FAIL=1; }
grep -q "hint=build-jobs+services building-homes" "$OUT/logcat-d2build.txt" \
  || { echo "FAIL empty-district seed hint missing"; FAIL=1; }
grep -q "astivale tool accepted tool=24 district=2 amount=0" "$OUT/logcat-seed.txt" \
  || { echo "FAIL seed tool not accepted"; FAIL=1; }
grep -q "astivale district seeded d=2 pieces=10" "$OUT/logcat-seed.txt" \
  || { echo "FAIL district 2 not seeded with ten pieces"; FAIL=1; }
grep -q "hint=building-jobs+services" "$OUT/logcat-seed.txt" \
  || { echo "FAIL seed hint did not switch to building"; FAIL=1; }
[ -s "$OUT/screenshot-seed.png" ] \
  || { echo "FAIL seed screenshot empty"; FAIL=1; }
grep -qE "astivale tool save generation=[0-9]+ districts=3" "$OUT/logcat-expansion.txt" \
  || { echo "FAIL founded district not persisted"; FAIL=1; }
grep -q "astivale city=reset generation=1 saved=1" "$OUT/logcat-reset.txt" \
  || { echo "FAIL new_city reset did not re-found generation 1"; FAIL=1; }
[ -s "$OUT/screenshot-reset.png" ] \
  || { echo "FAIL reset screenshot empty"; FAIL=1; }
# Crash markers count only for our package: the emulator's
# preinstalled apps (e.g. Gmail) crash on their own and must
# not fail the gate (2027-01-02 run 53250809456 false red).
if awk -v pkg="$PKG" '
  /FATAL EXCEPTION/ { fatal = 1; next }
  fatal && /Process: / {
    if (index($0, "Process: " pkg ", PID")) found = 1
    fatal = 0
  }
  /ANR in / { if (index($0, "ANR in " pkg)) found = 1 }
  END { exit !found }
' "$OUT/logcat.txt"; then
  echo "FAIL crash/ANR markers in logcat"; FAIL=1
fi
if [ "$FAIL" != 0 ]; then
  echo "EMULATOR SMOKE FAIL - fix internally, nothing to Nam"
  echo "-- launch.log --"; cat "$OUT/launch.log" || true
  echo "-- tag logcat (fail) --"; cat "$OUT/logcat-tags.txt" || true
  echo "-- crash context --"
  grep -E -B2 -A25 "FATAL EXCEPTION|Fatal signal|ANR in" "$OUT/logcat.txt" | head -80 || true
  exit 1
fi
echo "EMULATOR SMOKE OK pid=$PID (launch alive, screenshot+logcat in $OUT)"
