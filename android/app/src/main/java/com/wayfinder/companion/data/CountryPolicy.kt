package com.wayfinder.companion.data

/**
 * Which countries produce speed-camera alerts.
 *
 * The rule is **alert by default, opt out per country**: a country is silenced
 * only when the bundled table lists it with `false`. An unknown country — no
 * geocoder on the phone, an offline lookup, a code the table has never heard
 * of — follows [default], so a failed lookup can never silence an alert.
 *
 * Pure Kotlin, so the policy is checked on a plain JVM.
 */
class CountryPolicy(
    private val default: Boolean = true,
    private val overrides: Map<String, Boolean> = SHIPPED,
) {

    /** True when a camera in [countryCode] should raise an alert. */
    fun alertsFor(countryCode: String?): Boolean {
        val code = countryCode?.trim()?.uppercase() ?: return default
        if (code.isEmpty()) {
            return default
        }
        return overrides[code] ?: default
    }

    companion object {

        /**
         * The bundled per-country table, ISO 3166-1 alpha-2 codes.
         *
         * Empty on purpose: no country is opted out today, so the behaviour is
         * exactly what it was before the policy existed. To silence a country,
         * add it here:
         *
         *     val SHIPPED = mapOf("XX" to false)
         *
         * An entry with `true` switches a country back on if [default] is ever
         * flipped to `false`.
         */
        val SHIPPED: Map<String, Boolean> = emptyMap()
    }
}
