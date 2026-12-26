import Foundation

/// Something large that is made when it is first needed, used by several threads,
/// and let go when memory is short, but never while someone is using it.
final class Shared<Value: AnyObject>: @unchecked Sendable {
    private let make: () throws -> Value
    private let lock = NSLock()
    private var value: Value?
    private var users = 0
    private var isUnwanted = false

    init(_ make: @escaping () throws -> Value) {
        self.make = make
    }

    /// Blocks while the value is made.
    func use<Result>(_ block: (Value) throws -> Result) throws -> Result {
        let value = try acquire()
        defer { release() }
        return try block(value)
    }

    /// Lets go of the value now, or when its last user is done.
    func letGo() {
        lock.withLock {
            isUnwanted = true
            closeIfIdle()
        }
    }

    /// For use across suspending code. Every call needs one of `release`.
    func acquire() throws -> Value {
        try lock.withLock {
            isUnwanted = false
            let value = try self.value ?? make()
            self.value = value
            users += 1
            return value
        }
    }

    func release() {
        lock.withLock {
            users -= 1
            closeIfIdle()
        }
    }

    private func closeIfIdle() {
        if isUnwanted && users == 0 { value = nil }
    }
}
