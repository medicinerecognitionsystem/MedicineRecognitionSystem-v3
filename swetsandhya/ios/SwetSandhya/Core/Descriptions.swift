import Foundation
import SQLite3
import os

/// What an ingredient is for and who should not use it. Blank means that its label had none.
struct Description: Equatable {
    let purpose: String
    let warning: String
}

/// What the app knows about one ingredient.
enum Known: Equatable {
    case described(Description)
    case nothing
    /// The descriptions could not be opened, which is not the same as none.
    case unavailable
}

/// The descriptions that come with the app, in an SQLite file made by the core's
/// `tools/descriptions`. The internet is never needed, and new descriptions come with a
/// new version of the app.
final class Descriptions: @unchecked Sendable {
    private static let log = Logger(subsystem: "np.edu.mrs.swetsandhya", category: "descriptions")
    /// As in the core's `tools/descriptions/build.py`.
    private static let format = "1"

    private struct Failure: Error {
        let reason: String
    }

    private let lock = NSLock()
    /// Nil if it could not be opened.
    private let database: OpaquePointer?
    /// The day of the openFDA labels they were made from, such as "2026-12-25".
    let date: String?

    init(file: URL? = Bundle.main.url(forResource: "ingredient_descriptions", withExtension: "db")) {
        var database: OpaquePointer?
        var date: String?
        do {
            guard let file else { throw Failure(reason: "The file is missing") }
            let opened = try Self.open(file)
            database = opened
            date = try Self.firstRow(opened, "SELECT value FROM about WHERE key = 'date'")?.first
        } catch {
            Self.log.error("No descriptions: \(String(describing: error))")
        }
        self.database = database
        self.date = date
    }

    deinit { sqlite3_close(database) }

    /// `name` as the core gives it, in any case.
    func of(_ name: String) -> Known {
        guard let database else { return .unavailable }
        return lock.withLock {
            do {
                let row = try Self.firstRow(
                    database, "SELECT purpose, do_not_use FROM ingredient WHERE name = ?", name.lowercased()
                )
                guard let row else { return .nothing }
                return .described(Description(purpose: row[0], warning: row[1]))
            } catch {
                Self.log.error("Not read: \(String(describing: error))")
                return .unavailable
            }
        }
    }

    private static func open(_ file: URL) throws -> OpaquePointer {
        var opened: OpaquePointer?
        // Immutable: nothing in the app's bundle can change, and SQLite cannot write beside it.
        let result = sqlite3_open_v2(
            file.absoluteString + "?immutable=1", &opened, SQLITE_OPEN_READONLY | SQLITE_OPEN_URI, nil
        )
        guard let database = opened else { throw Failure(reason: "No memory") }
        do {
            guard result == SQLITE_OK else { throw failure(database) }
            guard try firstRow(database, "PRAGMA user_version")?.first == format else {
                throw Failure(reason: "Another format")
            }
            return database
        } catch {
            sqlite3_close(database)
            throw error
        }
    }

    private static func firstRow(
        _ database: OpaquePointer, _ query: String, _ value: String? = nil
    ) throws -> [String]? {
        var prepared: OpaquePointer?
        defer { sqlite3_finalize(prepared) }
        guard sqlite3_prepare_v2(database, query, -1, &prepared, nil) == SQLITE_OK else {
            throw failure(database)
        }
        if let value {
            // Tells SQLite to copy the text, which is gone after this call.
            let copied = unsafeBitCast(-1, to: sqlite3_destructor_type.self)
            guard sqlite3_bind_text(prepared, 1, value, -1, copied) == SQLITE_OK else {
                throw failure(database)
            }
        }
        switch sqlite3_step(prepared) {
        case SQLITE_ROW:
            return (0..<sqlite3_column_count(prepared)).map { column in
                sqlite3_column_text(prepared, column).map { String(cString: $0) } ?? ""
            }
        case SQLITE_DONE:
            return nil
        default:
            throw failure(database)
        }
    }

    private static func failure(_ database: OpaquePointer) -> Failure {
        Failure(reason: String(cString: sqlite3_errmsg(database)))
    }
}
