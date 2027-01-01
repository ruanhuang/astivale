# P3 device gate — checklist (internal)

> SUPERSEDED 2027-01-01 16:41: Nam ordered final-only delivery.
> Do not send intermediate APKs or ask Nam to install/screenshot/
> soak. Self-verify via CI + emulator smoke (EMULATOR_GATE.md);
> real-device P3 measurement happens only at final. The draft
> below is historical.

Precondition: CI green on the commit that contains thermal listener +
instance-count extra; debug APK artifact downloaded by Muse and sent
as a file in the Astivale tab (Nam has only a phone; never ask him to
dig through GitHub artifacts or paste anything).

## Message draft for Nam (Vietnamese, one phone task)

Astivale đã có bản thử hình ảnh 3D đầu tiên. Việc của Nam (khoảng
35 phút, chủ yếu là chờ): 1) Bấm file APK đính kèm để cài (nếu máy
hỏi, chọn cho phép cài từ ứng dụng này). 2) Rút sạc, mở app, để máy
nằm ngang, màn hình sáng, không bấm gì thêm trong 30 phút. 3) Sau
30 phút chụp màn hình gửi lại đây và nói máy có nóng/rung cảnh báo
không. Nếu app tự tắt hoặc màn hình đen, chụp lại và gửi ngay,
không cần chờ đủ 30 phút.

Note: default run is 12,000 instances (tier-L target). The 20,000
stretch run needs an intent extra a phone-only owner cannot set
without adb, so it stays a later gate unless a settings toggle is
added; do not claim the 20k gate from a 12k run.

## Evidence to collect back

- Screenshot after soak (scene visible, no corruption).
- Nam's report: heat, slowdown, crash/black screen, phone model if
  he volunteers it.
- Frame p50/p95/p99 + instances + frame total + thermal code are
  shown in an on-screen overlay (Kotlin TextView polling JNI stats
  1/s), so Nam's screenshot carries the numbers. Written locally
  2027-01-01; needs CI green + device confirmation that the overlay
  renders above the GameActivity surface.

## Device (known 2027-01-01)

Nam's phone: Samsung SM-A325F/DS (Galaxy A32 LTE), 6 GB RAM,
128 GB ROM, Android 13. This is the real-device reference for gate
evidence; it sits below the plan's primary tier assumptions, so a
pass here is conservative evidence, and a fail needs tier analysis
before changing targets. minSdk 29 / arm64-v8a APK is compatible
(Android 13 = API 33).


## Crash on first device run + v0.0.2 reissue (2027-01-01)

- v0.0.1 (commit 7f938b4) crashed on launch on Nam's SM-A325F/DS
  (Android 13): "ung dung tiep tuc dung", no screenshot/log.
- v0.0.2 (commit 3295300) hardens every silent-death path: library
  load and native calls are caught and shown on the overlay; the
  renderer publishes its init/draw stage or exact Vulkan failure
  (call + result code) to the overlay; Vulkan requests clamp to the
  loader API version, composite-alpha/present-mode/format choices
  are checked against surface support, partial-init shutdown is
  complete. Phase 1 foundations rode the same single push.
- Reissue criteria: CI green on 3295300, debug APK downloaded and
  sent in the Astivale tab. Nam installs v0.0.2, opens it, and
  either (a) sees the city + overlay -> proceed to the 30 min soak,
  or (b) screenshots the overlay error line -> next fix targets that
  exact stage. Do not claim the crash is fixed until (a) is seen.
