import XCTest
@testable import SwetSandhya

/// Runs the client against canned answers, through URLSession but without a network.
final class LabelWebTests: XCTestCase {
    private let base = "https://labels.test"

    private var web: LabelWeb {
        let configuration = URLSessionConfiguration.ephemeral
        configuration.protocolClasses = [StubProtocol.self]
        return LabelWeb(isAllowed: { $0.host() == "labels.test" }, configuration: configuration)
    }

    override func setUp() {
        StubProtocol.answers = []
        StubProtocol.requests = []
    }

    private func get(_ path: String = "/drug", timeoutMillis: Int = 5_000) async throws -> Answer {
        try await web.get(base + path, timeoutMillis: timeoutMillis)
    }

    func testAnyStatusIsAnAnswerWithItsBody() async throws {
        for status in [200, 404, 500] {
            StubProtocol.answers = [.init(status: status, body: "text \(status)")]

            let answer = try await get()

            XCTAssertEqual(answer, .response(status: status, body: Data("text \(status)".utf8)))
        }
        for request in StubProtocol.requests {
            XCTAssertEqual(request.httpMethod, "GET")
            XCTAssertEqual(request.url?.path(), "/drug")
            XCTAssertEqual(request.value(forHTTPHeaderField: "Accept"), "application/json")
            XCTAssertEqual(request.value(forHTTPHeaderField: "User-Agent"), "SwetSandhya")
        }
    }

    func testNoConnectionAndABrokenOneHaveFailed() async throws {
        StubProtocol.answers = [
            .init(error: .cannotConnectToHost),
            .init(error: .networkConnectionLost),
            // Cut off: fewer bytes than announced.
            .init(status: 200, headers: ["Content-Length": "9"], body: "half"),
        ]
        for _ in 0..<3 {
            let answer = try await get()
            XCTAssertEqual(answer, .failed)
        }
    }

    func testAnAnswerThatNeverEndsIsATimeout() async throws {
        let start = ContinuousClock.now
        StubProtocol.answers = [.init(status: 200, body: ".", isEndless: true)]

        let answer = try await get(timeoutMillis: 300)

        XCTAssertEqual(answer, .timeout)
        XCTAssertLessThan(ContinuousClock.now - start, .milliseconds(1_500))
    }

    func testCancellingDoesNotWaitForTheAnswer() async throws {
        StubProtocol.answers = [.init(status: 200, body: ".", isEndless: true)]
        let start = ContinuousClock.now

        let request = Task { try await get() }
        try await Task.sleep(for: .milliseconds(200))
        request.cancel()
        let result = await request.result

        XCTAssertThrowsError(try result.get()) { XCTAssertTrue($0 is CancellationError) }
        XCTAssertLessThan(ContinuousClock.now - start, .milliseconds(1_500))
    }

    func testRedirectsAreFollowedButNotToAnotherHost() async throws {
        StubProtocol.answers = [
            .init(status: 302, headers: ["Location": base + "/new"]), .init(status: 200, body: "here"),
        ]
        let followed = try await get("/old")
        XCTAssertEqual(followed, .response(status: 200, body: Data("here".utf8)))
        XCTAssertEqual(StubProtocol.requests.last?.url?.absoluteString, base + "/new")

        StubProtocol.requests = []
        StubProtocol.answers = [.init(status: 302, headers: ["Location": "https://other.test/"])]
        let refused = try await get()
        XCTAssertEqual(refused, .failed)
        XCTAssertEqual(StubProtocol.requests.count, 1)
    }

    func testRedirectsDoNotGoOnForEver() async throws {
        let again = StubProtocol.Answer(status: 302, headers: ["Location": base + "/again"])
        StubProtocol.answers = Array(repeating: again, count: 20)

        let answer = try await get()

        XCTAssertEqual(answer, .failed)
        // The first request and five redirects.
        XCTAssertEqual(StubProtocol.requests.count, 6)
    }

    func testOnlyTheTwoLabelServicesAreContactedAndOnlyOverHTTPS() async throws {
        for service in [
            "https://api.fda.gov/drug/label.json?limit=3", "https://rxnav.nlm.nih.gov/REST/rxcui.json",
        ] {
            XCTAssertTrue(LabelWeb.isLabelService(try XCTUnwrap(URL(string: service))), service)
        }
        for other in [
            "http://api.fda.gov/",
            "https://api.fda.gov:8000/",
            "https://api.fda.gov.example.com/",
            "https://api.fda.gov@example.com/",
            "https://example.com/api.fda.gov",
        ] {
            XCTAssertFalse(LabelWeb.isLabelService(try XCTUnwrap(URL(string: other))), other)
        }

        let configuration = URLSessionConfiguration.ephemeral
        configuration.protocolClasses = [StubProtocol.self]
        let answer = try await LabelWeb(configuration: configuration).get(base, timeoutMillis: 1_000)
        XCTAssertEqual(answer, .failed)
        XCTAssertTrue(StubProtocol.requests.isEmpty)
    }
}

/// Gives the prepared answers, one for each request.
final class StubProtocol: URLProtocol {
    struct Answer {
        var status = 0
        var headers: [String: String] = [:]
        var body = ""
        var isEndless = false
        var error: URLError.Code?
    }

    static var answers: [Answer] = []
    static var requests: [URLRequest] = []

    override class func canInit(with request: URLRequest) -> Bool { true }
    override class func canonicalRequest(for request: URLRequest) -> URLRequest { request }
    override func stopLoading() {}

    override func startLoading() {
        Self.requests.append(request)
        let answer = Self.answers.isEmpty
            ? Answer(error: .cannotFindHost) : Self.answers.removeFirst()
        if let code = answer.error {
            client?.urlProtocol(self, didFailWithError: URLError(code))
            return
        }
        let response = HTTPURLResponse(
            url: request.url!, statusCode: answer.status, httpVersion: "HTTP/1.1",
            headerFields: answer.headers
        )!
        if let target = answer.headers["Location"].flatMap(URL.init(string:)) {
            var next = request
            next.url = target
            client?.urlProtocol(self, wasRedirectedTo: next, redirectResponse: response)
        }
        client?.urlProtocol(self, didReceive: response, cacheStoragePolicy: .notAllowed)
        client?.urlProtocol(self, didLoad: Data(answer.body.utf8))
        if !answer.isEndless { client?.urlProtocolDidFinishLoading(self) }
    }
}
