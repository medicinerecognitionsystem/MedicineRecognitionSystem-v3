package np.edu.mrs.swetsandhya.data

/**
 * Something large that is made when it is first needed, used by several threads,
 * and let go when memory is short, but never while someone is using it.
 */
class Shared<T : AutoCloseable>(private val make: () -> T) {
    private var value: T? = null
    private var users = 0
    private var isUnwanted = false

    /** Blocks while the value is made. Works around suspending code too. */
    inline fun <R> use(block: (T) -> R): R {
        val value = acquire()
        try {
            return block(value)
        } finally {
            release()
        }
    }

    /** Lets go of the value now, or when its last user is done. */
    @Synchronized
    fun letGo() {
        isUnwanted = true
        closeIfIdle()
    }

    @PublishedApi
    @Synchronized
    internal fun acquire(): T {
        isUnwanted = false
        return (value ?: make().also { value = it }).also { users++ }
    }

    @PublishedApi
    @Synchronized
    internal fun release() {
        users--
        closeIfIdle()
    }

    private fun closeIfIdle() {
        if (!isUnwanted || users > 0) return
        value?.close()
        value = null
    }
}
