package np.edu.mrs.swetsandhya.data

import org.json.JSONArray

/** One ingredient recognised on a package. Blank fields mean that its label had none. */
data class Medicine(
    val genericName: String,
    val purpose: String,
    val warning: String,
    /** How closely the printed name matched, 0 to 100. */
    val confidence: Int? = null,
    /** The descriptions could not be opened, which is not the same as none. */
    val isUnavailable: Boolean = false,
) {
    val hasPurpose: Boolean get() = purpose.isNotBlank()
    val hasWarning: Boolean get() = warning.isNotBlank()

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

/** Everything recognised in a single photo. */
data class ScanResult(val medicines: List<Medicine>) {
    val names: List<String> get() = medicines.map(Medicine::genericName)

    /** With the medicines in [shown] first, in that order, so that nothing on screen moves. */
    fun inOrderOf(shown: List<String>) = ScanResult(
        medicines.sortedBy { shown.indexOf(it.genericName).let { at -> if (at < 0) shown.size else at } },
    )

    companion object {
        /** The core's list of names, each with what is [known] about it. */
        fun of(medicines: JSONArray, known: (String) -> Known) = ScanResult(
            (0 until medicines.length()).map { index ->
                val found = medicines.getJSONObject(index)
                val name = found.getString("name")
                val about = known(name)
                val description = (about as? Known.Described)?.description
                Medicine(
                    name,
                    description?.purpose.orEmpty(),
                    description?.warning.orEmpty(),
                    confidence = (found.opt("confidence") as? Number)?.toInt(),
                    isUnavailable = about == Known.Unavailable,
                )
            },
        )
    }
}
