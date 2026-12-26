package np.edu.mrs.swetsandhya.data

import org.json.JSONArray
import org.json.JSONObject

/** One medicine recognised on a package. Blank fields mean the label had none. */
data class Medicine(
    val genericName: String,
    val purpose: String,
    val warning: String,
    /** How closely the printed name matched, 0 to 100. */
    val confidence: Int? = null,
    /** The label details could not be fetched, which is not the same as none. */
    val isLabelUnreachable: Boolean = false,
    /** The label details are still being fetched. */
    val isLabelPending: Boolean = false,
) {
    val hasPurpose: Boolean get() = purpose.isNotBlank()
    val hasWarning: Boolean get() = warning.isNotBlank()

    /** openFDA has answered, also if it has no label. */
    val isLabelAnswered: Boolean get() = !isLabelPending && !isLabelUnreachable

    val isUnclear: Boolean get() = confidence != null && confidence < 100

    /** The purpose without the word "Purpose" that labels open it with. */
    val purposeText: String get() = capitalised(purpose.replace(LEADING_PURPOSE, ""))

    /** Fits in about two lines beside the photo. Many labels have whole paragraphs instead. */
    val hasShortPurpose: Boolean
        get() = hasPurpose && purposeText.length <= SHORT_PURPOSE && '\n' !in purposeText

    /** "Do not use" when the label opens with it, so the text need not repeat it. */
    val warningTitle: String get() = if (doNotUse == null) "Warning" else "Do not use"
    val warningText: String get() = doNotUse ?: warning

    internal val doNotUse: String?
        get() = LEADING_DO_NOT_USE.find(warning)
            ?.let { capitalised(warning.substring(it.range.last + 1)) }
            ?.ifEmpty { null }

    private companion object {
        const val SHORT_PURPOSE = 50
        val LEADING_PURPOSE = Regex("^\\s*purposes?\\b[\\s:]*", RegexOption.IGNORE_CASE)
        val LEADING_DO_NOT_USE = Regex("^\\s*do not use\\b[\\s:]*", RegexOption.IGNORE_CASE)

        fun capitalised(text: String) = text.trim().replaceFirstChar(Char::uppercase)
    }
}

/**
 * Everything recognised in a single photo.
 *
 * The core answers as v2's server did, with three parallel fields rather than a
 * list of objects:
 *
 * ```json
 * {
 *   "genericName": "Ibuprofen, Aspirin",
 *   "purpose":     ["Pain reliever", "Fever reducer"],
 *   "do_not_use":  ["If allergic to NSAIDs", "Stomach ulcers"]
 * }
 * ```
 *
 * `medicines` adds, in the same order, how each one was recognised.
 *
 * [fromJson] zips them into one [Medicine] each. A short, missing or
 * wrongly-typed field gives blank text rather than an exception: a card with an
 * empty section is better than a crash mid-scan.
 */
data class ScanResult(val medicines: List<Medicine>) {
    val names: List<String> get() = medicines.map(Medicine::genericName)

    /** With the medicines in [shown] first, in that order, so that nothing on screen moves. */
    fun inOrderOf(shown: List<String>) = ScanResult(
        medicines.sortedBy { shown.indexOf(it.genericName).let { at -> if (at < 0) shown.size else at } },
    )

    /** The same medicines, with what [labels] say about those of the same name. */
    fun withLabels(labels: List<Medicine>) = ScanResult(
        medicines.map { own ->
            labels.find { it.genericName == own.genericName }?.copy(confidence = own.confidence) ?: own
        },
    )

    /** For another try. The labels that were found stay. */
    fun withLabelsPendingAgain() = ScanResult(
        medicines.map {
            if (it.isLabelUnreachable) it.copy(isLabelUnreachable = false, isLabelPending = true) else it
        },
    )

    /** For a lookup that broke off. */
    fun withoutPendingLabels() = ScanResult(
        medicines.map {
            if (it.isLabelPending) it.copy(isLabelUnreachable = true, isLabelPending = false) else it
        },
    )

    companion object {
        /** The medicines a photo was found to show, before anything is known about them. */
        fun ofNames(medicines: JSONArray) = ScanResult(
            (0 until medicines.length()).map { index ->
                val found = medicines.getJSONObject(index)
                medicine(found.getString("name"), "", "", found).copy(isLabelPending = true)
            },
        )

        /** While the lookup is not [isComplete], what cannot be reached is still to come. */
        fun fromJson(json: JSONObject, isComplete: Boolean = true): ScanResult {
            val names = (json.opt("genericName") as? String).orEmpty()
                .split(',')
                .map(String::trim)
                .filter(String::isNotEmpty)
            val purposes = strings(json.opt("purpose"))
            val warnings = strings(json.opt("do_not_use"))
            val recognised = json.optJSONArray("medicines")

            // Trust whichever field describes the most medicines, so a name
            // list that failed to split still surfaces every purpose sent.
            val count = maxOf(names.size, purposes.size, warnings.size)

            return ScanResult(
                (0 until count).mapNotNull { index ->
                    val name = names.getOrElse(index) { "" }
                    val purpose = purposes.getOrElse(index) { "" }
                    val warning = warnings.getOrElse(index) { "" }

                    if (name.isEmpty() && purpose.isEmpty() && warning.isEmpty()) {
                        null
                    } else {
                        val found = recognised?.optJSONObject(index) ?: JSONObject()
                        val isMissing = found.opt("labelStatus") == "unreachable"
                        medicine(name.ifEmpty { "Unnamed medicine" }, purpose, warning, found).copy(
                            isLabelUnreachable = isMissing && isComplete,
                            isLabelPending = isMissing && !isComplete,
                        )
                    }
                },
            )
        }

        private fun medicine(name: String, purpose: String, warning: String, found: JSONObject) =
            Medicine(
                name,
                purpose,
                warning,
                confidence = (found.opt("confidence") as? Number)?.toInt(),
            )

        private fun strings(value: Any?): List<String> {
            if (value !is JSONArray) return emptyList()
            return (0 until value.length()).map { index ->
                val item = value.opt(index)
                if (item == null || item == JSONObject.NULL) "" else item.toString().trim()
            }
        }
    }
}
