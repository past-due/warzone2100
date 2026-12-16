# Warzone 2100 for Android

The full game for Android phones, tablets, and Chromebooks, designed for a great mobile & touch
gameplay experience.

## Requirements and compatibility

| | |
|---|---|
| **Android** | 10 (API 29) or later |
| **Processor** | 64-bit: `arm64-v8a` (nearly all phones and tablets) or `x86_64` (ex. some Chromebooks, and emulators). 32-bit devices aren't supported. |
| **Graphics** | Vulkan (on devices with a recent, conformant driver), with OpenGL ES 3.0 as a fallback |
| **Screen** | At least 640x360 dp in landscape, which fits most phones |
| **Input** | Touch, mouse and keyboard, or a gamepad |

## Designed for Android

**Screen and input**
- The display scale follows the screen's density, and the window as it changes (split screen, a desktop window, or
  folding and unfolding a phone).
- The HUD and menus stay clear of display cutouts and rounded corners, with compact layouts for small screens.
- Touch gestures, larger touch targets, and light vibrations for long-presses and drags.
- Android's own keyboard for touch, and the game's built-in one with a gamepad. A typing line stays visible above
  Android's keyboard when it covers the text being edited.
- The Back button and gesture go back through the menus, and leave the app at the main menu. Android 13 and later show
  the predictive back animation.

**In the background**
- Single-player games are saved when you switch away, so *Continue* picks up where you left off if Android closes the
  app.
- Network games keep running for a short while, with a notification that counts down until you leave the game.

**Network and privacy**
- Large downloads can wait for an unmetered network, and network games use Wi-Fi low-latency mode.
- The lobby and the HUD say when your own Wi-Fi is weak, as it slows the game for everyone.
- One *Online features* setting covers everything that uses the network.
- No proprietary SDKs, such as Google Play services or ad SDKs.

**Updates**
- The game downloads and installs its own updates, and checks them first. When an app store that updates its apps
  installed it, it leaves updates to the store.

**Graphics, sound, and files**
- High-performance 3D graphics, with advanced Vulkan support (and OpenGL ES as a fallback for older devices).
- Sound plays through AAudio, with an optional low-latency output.
- Your saves, maps, mods, music, and replays are in the system's Files app, under "Warzone 2100".
- Replays (`.wzrp`) open from other apps.
- Settings and player profiles are included in encrypted cloud backups. Saves, maps, and mods also move when you
  transfer to a new device.

## Getting the APKs

| File | For |
|---|---|
| `warzone2100_android_arm64-v8a.apk` | Nearly all phones and tablets |
| `warzone2100_android_x86_64.apk` | Devices with Intel or AMD processors, and emulators |
| `warzone2100_android_universal.apk` | Either, as a larger download |

Android asks you to allow installs from the app that opens the APK (ex. your browser or file manager).

### Releases

Download an APK from the assets of a [release](https://github.com/Warzone2100/warzone2100/releases).

### Development builds

Development builds are named "Warzone 2100 (dev)". They install next to a release, with their own saves and settings.

1. View the **[latest successful Android builds](https://github.com/Warzone2100/warzone2100/actions?query=workflow%3AAndroid+branch%3Amaster+event%3Apush+is%3Asuccess)**.
2. Select the latest workflow run in the table / list.
   This should display a list of **Artifacts** from the run.
3. Download `warzone2100_android_arm64-v8a_signed`, or the `_signed` artifact for your device. (Android can't install the
   APKs in `warzone2100_android_unsigned`.)
4. Extract the APK from the downloaded .zip, if your browser didn't.

> Note: A free GitHub account is currently required to download the artifacts.

Builds of pull requests and forks aren't signed by the project, and are named "unofficial".

## Verifying the APKs

### Where it was built

With the [GitHub CLI](https://cli.github.com), check that the project's own workflow built and signed the APK:
```shell
gh attestation verify warzone2100_android_arm64-v8a.apk --repo Warzone2100/warzone2100 \
  --signer-workflow Warzone2100/warzone2100/.github/workflows/CI_android.yml
```

### Who signed it

With `apksigner`, from the Android SDK's build-tools:
```shell
apksigner verify --print-certs warzone2100_android_arm64-v8a.apk
```
The SHA-256 digest of the certificate for `V3.0 Signer` (`Signer #1` before build-tools 37) must be the main one below.
Build-tools 37 and later also list the two for Android 17. Earlier versions may warn about an unknown attribute,
which is expected.

| Package | Certificate | SHA-256 |
|---|---|---|
| `net.wz2100.warzone2100` (releases) | Main | `b1304ea3338ba26570d7e5f3cf1d898a8b7d33d06faec254591c2e18ef21cdf2` |
| | Android 17, ML-DSA | `819abd95f028e87715456c760503df975a91c41ebce40ee2a263a50b6d612d82` |
| | Android 17, RSA | `ef752a41c500186c5b16f86db8e7024d81c62dd176328cd7454b334272397d7b` |
| `net.wz2100.warzone2100.dev` (development builds) | Main | `c31bee44abbe9e5c23c926a10927fd6e0b38bf12ec19a0974a533afd6677339e` |
| | Android 17, ML-DSA | `0a66bd5e4c18c1e50cabb56ef5666971b36fbec4628ae91b1e61b83e4692b12e` |
| | Android 17, RSA | `04b5328f4146fd05194e3e7ebcd93fd187323b18c24a37336c95a91101990606` |

On the device, [AppVerifier](https://github.com/soupslurpr/AppVerifier) can check the installed app against the release's
certificate:
```
net.wz2100.warzone2100
B1:30:4E:A3:33:8B:A2:65:70:D7:E5:F3:CF:1D:89:8A:8B:7D:33:D0:6F:AE:C2:54:59:1C:2E:18:EF:21:CD:F2
```
On Android 17 and later, the installed app's certificate is the ML-DSA one.

Once an official build is installed, Android only accepts updates signed with the same keys.
