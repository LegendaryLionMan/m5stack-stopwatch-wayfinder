package com.wayfinder.companion.data

/**
 * The country a position is in.
 *
 * Blocking by contract: the caller runs [countryAt] on a worker. `null` means
 * "not known", never "no alerts" — [CountryPolicy] decides what an unknown
 * country does.
 */
interface CountryResolver {
    /** The ISO 3166-1 alpha-2 code, or null when it cannot be determined. */
    fun countryAt(latitude: Double, longitude: Double): String?
}
