package np.edu.mrs.swetsandhya.data

import org.json.JSONObject

/** What the phone read in one photo. No network was needed for it. */
class Reading(
    val outcome: Outcome,
    /** The names, and what is known about them. */
    val result: ScanResult = ScanResult(emptyList()),
    /** "Could be X or Y. Check the packet", when [outcome] is UNCERTAIN. */
    val message: String = "",
    /** Whether there were any letters at all. */
    val hasText: Boolean = true,
    /**
     * Only the largest lines were read so far. Then a name that was found is right,
     * but others may follow, and any other [outcome] means nothing yet.
     */
    val isEarly: Boolean = false,
) {
    /** In no order: the first names can come in another one than all of them. */
    val names: Set<String> get() = result.names.toSet()

    enum class Outcome { FOUND, UNCERTAIN, NOTHING, BAD_IMAGE }

    companion object {
        /** From the core's `scan_json`; its README lists the fields. */
        fun fromJson(json: JSONObject, isEarly: Boolean = false, known: (String) -> Known): Reading {
            val lines = json.getJSONArray("lines")
            return Reading(
                outcome = when (json.getString("status")) {
                    "found" -> Outcome.FOUND
                    "uncertain" -> Outcome.UNCERTAIN
                    "bad_image" -> Outcome.BAD_IMAGE
                    else -> Outcome.NOTHING
                },
                result = ScanResult.of(json.getJSONArray("medicines"), known),
                message = json.getString("message"),
                hasText = (0 until lines.length()).any { index ->
                    lines.getJSONObject(index).getString("text").any(Char::isLetter)
                },
                isEarly = isEarly,
            )
        }
    }
}
