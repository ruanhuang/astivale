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
"$ADB" shell am start -W -n "$PKG/.MainActivity" --ei tool 1 --ei district 0 --ei amount 10 --ei cell_x 5 --ei cell_z 7 --ei cam 1 | tee "$OUT/launch2.log"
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
# Fifth launch: fixed-yaw instances only (debug_draw 5).
# Mode 4 streaked at the left silhouette (53210687611);
# if mode 5 is clean the ground slab interaction is the
# cause, if it streaks the instance draw alone is.
"$ADB" shell am force-stop "$PKG" || true
sleep 2
"$ADB" shell am start -W -n "$PKG/.MainActivity" --ei debug_draw 5 | tee "$OUT/launch5.log"
sleep 10
"$ADB" exec-out screencap -p > "$OUT/screenshot-fixed-instances.png" || true
"$ADB" logcat -d > "$OUT/logcat-fixed-instances.txt" || true
# Sixth launch: fixed-yaw half instances (debug_draw 6).
# Mode 5 streaked => instance draw; mode 6 halves the
# instance count to split base city vs placement tail.
"$ADB" shell am force-stop "$PKG" || true
sleep 2
"$ADB" shell am start -W -n "$PKG/.MainActivity" --ei debug_draw 6 | tee "$OUT/launch6.log"
sleep 10
"$ADB" exec-out screencap -p > "$OUT/screenshot-fixed-half.png" || true
"$ADB" logcat -d > "$OUT/logcat-fixed-half.txt" || true
# Seventh launch: fixed-yaw sparse 100 instances
# (debug_draw 7). Mode 6 half still streaked
# (53216952492) => base city/pipeline; sparse split
# per-instance geometry vs density aliasing.
"$ADB" shell am force-stop "$PKG" || true
sleep 2
"$ADB" shell am start -W -n "$PKG/.MainActivity" --ei debug_draw 7 | tee "$OUT/launch7.log"
sleep 10
"$ADB" exec-out screencap -p > "$OUT/screenshot-fixed-sparse.png" || true
"$ADB" logcat -d > "$OUT/logcat-fixed-sparse.txt" || true
# Eighth launch: sparse 100 + cull-off pipeline
# (debug_draw 8). Mode 7 streaked (53219301236).
"$ADB" shell am force-stop "$PKG" || true
sleep 2
"$ADB" shell am start -W -n "$PKG/.MainActivity" --ei debug_draw 8 | tee "$OUT/launch8.log"
sleep 10
"$ADB" exec-out screencap -p > "$OUT/screenshot-fixed-nocull.png" || true
"$ADB" logcat -d > "$OUT/logcat-fixed-nocull.txt" || true

# Launch 9: single mid-city instance (debug_draw 9).
# Mode 8 cull-off streaked (53222517982): not culling.
"$ADB" shell am force-stop "$PKG" || true
sleep 2
"$ADB" shell am start -W -n "$PKG/.MainActivity" --ei debug_draw 9 | tee "$OUT/launch9.log"
sleep 12
"$ADB" exec-out screencap -p > "$OUT/screenshot-fixed-single.png" || true
"$ADB" logcat -d > "$OUT/logcat-fixed-single.txt" || true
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
grep -q "astivale tool applied count=1" "$OUT/logcat.txt" \
  || { echo "FAIL scripted player tool never applied"; FAIL=1; }
grep -qE "astivale placement scene instances=[1-9]" "$OUT/logcat.txt" \
  || { echo "FAIL placed cell never reached renderer scene"; FAIL=1; }
grep -q "astivale objective 1:" "$OUT/logcat.txt" \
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
grep -q "astivale debug draw mode=5" "$OUT/logcat-fixed-instances.txt" \
  || { echo "FAIL fixed-instances debug launch not logged"; FAIL=1; }
[ -s "$OUT/screenshot-fixed-instances.png" ] \
  || { echo "FAIL fixed-instances screenshot empty"; FAIL=1; }
grep -q "astivale debug draw mode=6" "$OUT/logcat-fixed-half.txt" \
  || { echo "FAIL fixed-half debug launch not logged"; FAIL=1; }
[ -s "$OUT/screenshot-fixed-half.png" ] \
  || { echo "FAIL fixed-half screenshot empty"; FAIL=1; }
grep -q "astivale debug draw mode=7" "$OUT/logcat-fixed-sparse.txt" \
  || { echo "FAIL fixed-sparse debug launch not logged"; FAIL=1; }
[ -s "$OUT/screenshot-fixed-sparse.png" ] \
  || { echo "FAIL fixed-sparse screenshot empty"; FAIL=1; }
# Third launch must load the generation-2 save (regression:
# read_generation chunk-count bug made it fall back).
grep -q "astivale city=loaded generation=3 saved=1" "$OUT/logcat-steep.txt" \
  || { echo "FAIL third launch did not load persisted city generation 3"; FAIL=1; }
if grep -E "FATAL EXCEPTION|ANR in $PKG|Process: $PKG, PID" \
     "$OUT/logcat.txt" >/dev/null; then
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
