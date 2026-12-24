# The Wayfinder Android companion app

The phone is the brain of the system: it computes the route, renders the
basemap and pushes both to the watch over BLE using TPATH/1.

The app now acts as a zero-typing **Wayfinder Bridge**:
- **Auto-Mirror (Option A):** reads ongoing turn-by-turn notifications from Google Maps, Waze, OsmAnd, Organic Maps, HERE WeGo, and Sygic, and pairs them with a live light-mode OSM basemap patch.
- **1-Tap Share-to-Wayfinder (Option B):** accepts `ACTION_SEND` (`text/plain`) and `ACTION_VIEW` (`geo:`) shares straight from Google Maps, resolves the destination, computes the full royal-blue route (keyless OSRM + OSM tiles, or Google Routes/Static Maps if you save an API key), and streams it to the watch.

The app has **no third-party runtime dependencies**. It uses only the Android
framework: `BluetoothGatt` for the link, `NotificationListenerService` for
auto-mirroring, `LocationManager` for the position, `HttpURLConnection` for
routing/tiles and `org.json` for the responses.

---

## Building

```bash
cd android
./gradlew assembleDebug        # or: gradle assembleDebug
adb install -r app/build/outputs/apk/debug/app-debug.apk
```

Use JDK 17 and the Android SDK (compile SDK 34, build tools 34). The checked-in Gradle 8.7 wrapper runs as `./gradlew` on POSIX or `gradlew.bat` on Windows.

### `local.properties`

```properties
sdk.dir=C:/path/to/Android/Sdk
```

> **Use forward slashes.** `local.properties` is read by Java's
> `Properties.load`, which treats a backslash as an escape character. A
> Windows path written with backslashes is silently mangled into something
> like `C:devm5-stopwatch-wayfinder.android-sdk`, and the build then fails
> with `Could not determine the dependencies of null` and
> `The filename, directory name, or volume label syntax is incorrect`.

The Google API key can also live there:

```properties
GOOGLE_MAPS_API_KEY=AIza...
```


## The Google API key

The key never leaves the phone. It is read from the app's own entry field and
stored in the app's private preferences, and it is only ever sent to Google's
endpoints. It is never put in the APH, never logged and never sent to the
watch.

To restrict the key, which you should: in the Google Cloud console, create a
key restricted to *Maps Static API* and *Routes API*, and restrict it to the
Android app by package name (`com.wayfinder.companion`) and SHA-1 of the
signing certificate.

A key can also be supplied at build time through `local.properties`:

```properties
GOOGLE_MAPS_API_KEY=AIza...
```

It then lands in `BuildConfig.GOOGLE_MAPS_API_KEY`. The field in the app
still wins, so the app works with a key that was never committed.

### Which APIs to enable

* **Routes API** (`routes.googleapis.com`) for the geometry and the
  turn-by-turn instructions.
* **Maps Static API** (`maps.googleapis.com`) for the rendered basemap.

The Directions API is not used: it entered Legacy status in October 2026 and
cannot be enabled for new Cloud projects.

## Using the app

1. Power on the watch — it boots into **Wayfinder Standby** and advertises `M5StopWatch`.
2. **Option A (zero-tap Auto-Mirror):** open Wayfinder, tap **Enable Notification Access**, grant Wayfinder access, and tap **Connect Watch**. Start navigating in Google Maps or Waze as usual.
3. **Option B (1-tap full blue route):** in Google Maps, tap **Share → Wayfinder** on any destination. Wayfinder computes the full route with OSRM + OSM (or Google APIs if you entered an optional key in *Advanced / Test*).
4. **Offline demo:** open *Advanced / Test* and tap **Run Offline Demo** to test without GPS or external apps.

The log panel shows the link state, active mode, handshake, decoded route,
decoded basemap, and watch state.

## The files

| File | What it does |
| --- | --- |
| `tpath/TpathProtocol.kt` | The wire constants, mirroring the C header. |
| `tpath/TpathCodec.kt` | Framing, the CRC and one builder or parser per message. |
| `ble/TpathBleClient.kt` | The GATT central: scan, connect, subscribe, send. |
| `data/GoogleRoutesClient.kt` | Optional Google Routes API (when API key is set). |
| `data/GoogleStaticMapsClient.kt` | Optional Google Static Maps API (when API key is set). |
| `data/OsrmRoutesClient.kt` | Keyless OSRM driving router for Share-to-Wayfinder. |
| `data/OsrmManeuverMapper.kt` | Pure-Kotlin OSRM maneuver & instruction mapper. |
| `data/OsmBasemapClient.kt` | Keyless 936×936 OSM tile stitcher with 64-tile LRU cache & fallback grid. |
| `data/WebMercatorMath.kt` | Pure-Kotlin Web Mercator math matching `core/geo.cpp`. |
| `data/NavNotificationParser.kt` | Pure-Kotlin Google Maps / Waze / OsmAnd notification parser. |
| `data/ManeuverIconClassifier.kt` | Pure-Kotlin arrow-icon classifier for icon-only notifications. |
| `data/MirrorRouteBuilder.kt` | Pure-Kotlin single-turn route builder & republish throttle. |
| `data/ShareDestinationParser.kt` | Pure-Kotlin parser for Google Maps URLs, short links, `geo:` URIs & text. |
| `data/DestinationResolver.kt` | Redirect follower + Android Geocoder / Nominatim resolver. |
| `NavNotificationListener.kt` | `NotificationListenerService` forwarding active nav turns to `NavService`. |
| `data/LocationProvider.kt` | 1 Hz fixes & cached `bestKnownLocation()` from `LocationManager`. |
| `data/SpeedCamera.kt` | The camera record, the Overpass query box and the source seam. |
| `data/OsmSpeedCameraClient.kt` | Speed cameras from OpenStreetMap, through Overpass. |
| `data/RouteProjection.kt` | Projects a point onto the route polyline. |
| `data/CountryPolicy.kt` | Which countries alert: on by default, opt out per country. |
| `data/CountryResolver.kt` | The seam for "which country is this position in". |
| `data/GeocoderCountryResolver.kt` | That seam, on the platform geocoder: no key, no permission. |
| `data/HazardTracker.kt` | Picks the camera ahead on the route and gates it by country. |
| `data/HazardLog.kt` | The tracker's logging seam, so it can run without Android. |
| `data/AndroidHazardLog.kt` | That seam, on logcat. |
| `NavService.kt` | Persistent foreground bridge (`BRIDGE`, `MIRROR`, `SHARED_ROUTE`, `DEMO`). |
| `MainActivity.kt` | Wayfinder Bridge dashboard + `ACTION_SEND` / `geo:` handler. |

## Speed-camera alerts and the country policy

`HazardTracker` turns "camera ahead on the route" into a `HAZARD` frame. It
fetches cameras from OpenStreetMap through Overpass (no key, no account) into a
box around the **0.01° cell** the fix falls in — never the exact fix, so the
server learns which cell the phone is in, not where it is.

Which countries alert is a bundled table in `CountryPolicy`:

* **Alerts are on by default.** `SHIPPED` is empty, so no country is silenced
  today and the behaviour is what it was before the policy existed.
* **Opt a country out** by adding its ISO 3166-1 alpha-2 code:
  `val SHIPPED = mapOf("XX" to false)`.
* **An unknown country follows the default**, so a missing geocoder, an offline
  lookup or a code the table has never seen can never silence an alert.

The country comes from the platform `Geocoder`: no key, no account and no
permission. It is resolved on the worker thread — once per session, and again
when the fix leaves a half-degree box around the last lookup, which is a border
crossing rather than a junction. When the country does not alert, the tracker
stops fetching cameras and takes the pill down with a single `HAZARD_NONE`
frame.

> The camera data is ODbL: the app has to credit OpenStreetMap contributors
> wherever it ships.

## Checking the codec against the watch

The codec is plain Kotlin with no Android imports, so it can be compiled and
run on a desktop JVM and compared against the test vectors that are
generated from the C header:

```bash
cd android
kotlinc -nowarn \
    app/src/main/java/com/wayfinder/tpath/TpathProtocol.kt \
    app/src/main/java/com/wayfinder/tpath/TpathCodec.kt \
    tools/VectorCheck.kt -include-runtime -d /tmp/vectorcheck.jar
java -jar /tmp/vectorcheck.jar ../testvectors/vectors.json
```

It prints `15 checks, 0 failure(s)` when the Android codec and the watch
agree on every byte.

## Checking the hazard policy on a desktop JVM

The tracker, the policy and the query box carry no Android imports — Overpass,
the geocoder and logcat all arrive through interfaces — so the whole decision
runs without a phone:

```bash
cd android
kotlinc -nowarn \
    app/src/main/java/com/wayfinder/companion/data/SpeedCamera.kt \
    app/src/main/java/com/wayfinder/companion/data/HazardLog.kt \
    app/src/main/java/com/wayfinder/companion/data/CountryPolicy.kt \
    app/src/main/java/com/wayfinder/companion/data/CountryResolver.kt \
    app/src/main/java/com/wayfinder/companion/data/HazardTracker.kt \
    app/src/main/java/com/wayfinder/companion/data/RouteProjection.kt \
    app/src/main/java/com/wayfinder/tpath/TpathProtocol.kt \
    app/src/main/java/com/wayfinder/tpath/TpathCodec.kt \
    tools/HazardPolicyCheck.kt -include-runtime -d /tmp/hazardcheck.jar
java -jar /tmp/hazardcheck.jar
```

`verify.sh` runs exactly this, and fails if one of those files grows an
`import android…` line, because that is how the policy quietly stops being
testable.

## What still has to be tested on a device

* The BLE transfer rate with a real watch in the room. The design assumes
  20 KB/s; the ESP32-S3 measures 30-60 KB/s with an Android central.
* Whether the foreground service keeps the fixes flowing on the phone's
  aggressive battery optimisation. The service is a foreground service with
  the `location` type, which is what Android requires.
* The battery cost of the radio. The watch's screen is the cheap part; the
  phone's BLE radio is not.
