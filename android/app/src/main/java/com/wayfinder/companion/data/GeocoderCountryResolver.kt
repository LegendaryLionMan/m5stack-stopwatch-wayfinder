package com.wayfinder.companion.data

import android.content.Context
import android.location.Geocoder
import java.util.Locale

/**
 * The country for a position, from the platform geocoder.
 *
 * No key, no account and no permission: `Geocoder` is part of the framework,
 * and it is the same lookup the platform uses for its own purposes. It returns
 * null when no geocoder backend is present or the lookup fails (offline, no
 * backend), and [CountryPolicy] then falls back to its default, so a failed
 * lookup can never silence an alert.
 *
 * The synchronous `getFromLocation` is deprecated from API 33 in favour of the
 * callback form. It still works on every level the app supports, and this is
 * already on a worker thread, so blocking here is the simpler of the two.
 */
class GeocoderCountryResolver(private val context: Context) : CountryResolver {

    @Suppress("DEPRECATION")
    override fun countryAt(latitude: Double, longitude: Double): String? {
        if (!Geocoder.isPresent()) {
            return null
        }
        return try {
            Geocoder(context, Locale.getDefault())
                .getFromLocation(latitude, longitude, 1)
                ?.firstOrNull()
                ?.countryCode
                ?.takeIf { it.length == 2 }
        } catch (error: Exception) {
            // IOException when the backend is unreachable, and
            // IllegalArgumentException for a position it cannot take.
            null
        }
    }
}
