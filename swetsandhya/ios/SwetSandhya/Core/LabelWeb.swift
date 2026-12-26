import Foundation

/// Fetches what the core asks for, and nothing from anywhere else.
final class LabelWeb: Sendable {
    /// The only two hosts the app ever contacts: US names, and labels.
    private static let hosts: Set<String> = ["rxnav.nlm.nih.gov", "api.fda.gov"]
    private static let maxRedirects = 5

    static func isLabelService(_ url: URL) -> Bool {
        url.scheme?.lowercased() == "https"
            && hosts.contains(url.host()?.lowercased() ?? "")
            && [nil, 443].contains(url.port)
    }

    private let isAllowed: @Sendable (URL) -> Bool
    private let session: URLSession

    init(
        isAllowed: @escaping @Sendable (URL) -> Bool = LabelWeb.isLabelService,
        configuration: URLSessionConfiguration = .ephemeral
    ) {
        configuration.urlCache = nil
        configuration.httpCookieStorage = nil
        self.isAllowed = isAllowed
        session = URLSession(configuration: configuration)
    }

    deinit { session.finishTasksAndInvalidate() }

    /// The limit covers everything from finding the address to the last byte.
    /// URLSession's own limit would not do: it starts again with every byte, and
    /// openFDA has trickled for over a minute. Throws only if it is cancelled.
    func get(_ url: String, timeoutMillis: Int) async throws -> Answer {
        guard let url = URL(string: url), isAllowed(url) else { return .failed }
        return try await withThrowingTaskGroup(of: Answer.self) { group in
            defer { group.cancelAll() }
            group.addTask { try await self.fetch(url, timeoutMillis: timeoutMillis) }
            group.addTask {
                try await Task.sleep(for: .milliseconds(timeoutMillis))
                return .timeout
            }
            let answer = try await group.next() ?? .failed
            try Task.checkCancellation()
            return answer
        }
    }

    private func fetch(_ url: URL, timeoutMillis: Int) async throws -> Answer {
        var request = URLRequest(
            url: url,
            cachePolicy: .reloadIgnoringLocalCacheData,
            timeoutInterval: Double(timeoutMillis) / 1000
        )
        request.setValue("application/json", forHTTPHeaderField: "Accept")
        // Apple's own text names the system's version.
        request.setValue("SwetSandhya", forHTTPHeaderField: "User-Agent")

        let redirects = Redirects(isAllowed: isAllowed, left: Self.maxRedirects)
        do {
            // URLSession unzips the answer itself.
            let (body, response) = try await session.data(for: request, delegate: redirects)
            guard let response = response as? HTTPURLResponse, !redirects.wasRefused else {
                return .failed
            }
            return Self.isCutOff(body, response)
                ? .failed
                : .response(status: response.statusCode, body: body)
        } catch let error as URLError {
            switch error.code {
            case .cancelled: throw CancellationError()
            case .timedOut: return .timeout
            default: return .failed
            }
        }
    }

    /// Shorter than announced. For an answer that came zipped, the length says nothing.
    private static func isCutOff(_ body: Data, _ response: HTTPURLResponse) -> Bool {
        let encoding = response.value(forHTTPHeaderField: "Content-Encoding") ?? "identity"
        return encoding.lowercased() == "identity" && response.expectedContentLength > body.count
    }
}

/// Follows redirects, but not to another host and not for ever.
private final class Redirects: NSObject, URLSessionTaskDelegate, @unchecked Sendable {
    private let isAllowed: @Sendable (URL) -> Bool
    private let lock = NSLock()
    private var left: Int
    private var refused = false

    init(isAllowed: @escaping @Sendable (URL) -> Bool, left: Int) {
        self.isAllowed = isAllowed
        self.left = left
    }

    var wasRefused: Bool { lock.withLock { refused } }

    func urlSession(
        _ session: URLSession,
        task: URLSessionTask,
        willPerformHTTPRedirection response: HTTPURLResponse,
        newRequest request: URLRequest,
        completionHandler: @escaping (URLRequest?) -> Void
    ) {
        let isFine = request.url.map(isAllowed) ?? false
        let follows = lock.withLock {
            left -= 1
            if !isFine || left < 0 { refused = true }
            return !refused
        }
        completionHandler(follows ? request : nil)
    }
}
