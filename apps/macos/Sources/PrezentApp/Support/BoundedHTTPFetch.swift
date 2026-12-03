import Foundation

/// One HTTP GET with a hard cap on the body size and an optional veto over every redirect target.
/// `URLSession.data(for:)` buffers whatever a server sends and follows redirects anywhere; a
/// misbehaving or hostile page could exhaust memory or bounce the request to a LAN-only address.
final class BoundedHTTPFetch: NSObject, URLSessionDataDelegate, @unchecked Sendable {
    enum Failure: LocalizedError {
        case bodyTooLarge(limit: Int)
        case redirectRefused(host: String)

        var errorDescription: String? {
            switch self {
            case let .bodyTooLarge(limit):
                return "the response is larger than \(limit / (1024 * 1024)) MB"
            case let .redirectRefused(host):
                return "the site redirected to a non-public address (\(host))"
            }
        }
    }

    private let maxBytes: Int
    private let allowRedirect: (@Sendable (URL) -> Bool)?
    // Everything below is only touched on the session's serial delegate queue.
    private var body = Data()
    private var failure: Failure?
    private var continuation: CheckedContinuation<(Data, URLResponse), Error>?
    // Guards the hand-off between the caller's task (start / cancel) and the delegate queue.
    private let lock = NSLock()
    private var task: URLSessionDataTask?
    private var isCancelled = false

    private init(maxBytes: Int, allowRedirect: (@Sendable (URL) -> Bool)?) {
        self.maxBytes = maxBytes
        self.allowRedirect = allowRedirect
    }

    static func data(
        for request: URLRequest,
        maxBytes: Int,
        allowRedirect: (@Sendable (URL) -> Bool)? = nil
    ) async throws -> (Data, URLResponse) {
        let fetch = BoundedHTTPFetch(maxBytes: maxBytes, allowRedirect: allowRedirect)
        let session = URLSession(configuration: .default, delegate: fetch, delegateQueue: nil)
        // The session retains its delegate until invalidated.
        defer { session.finishTasksAndInvalidate() }
        return try await withTaskCancellationHandler {
            try await withCheckedThrowingContinuation { continuation in
                fetch.start(request, in: session, continuation: continuation)
            }
        } onCancel: {
            fetch.cancel()
        }
    }

    private func start(
        _ request: URLRequest,
        in session: URLSession,
        continuation: CheckedContinuation<(Data, URLResponse), Error>
    ) {
        let task = session.dataTask(with: request)
        lock.lock()
        self.continuation = continuation
        self.task = task
        let alreadyCancelled = isCancelled
        lock.unlock()
        task.resume()
        // Cancelled before the request existed: still run it through didCompleteWithError so the
        // continuation is resumed exactly once.
        if alreadyCancelled { task.cancel() }
    }

    private func cancel() {
        lock.lock()
        isCancelled = true
        let task = self.task
        lock.unlock()
        task?.cancel()
    }

    func urlSession(
        _ session: URLSession,
        task: URLSessionTask,
        willPerformHTTPRedirection response: HTTPURLResponse,
        newRequest request: URLRequest,
        completionHandler: @escaping (URLRequest?) -> Void
    ) {
        if let allowRedirect, let target = request.url, !allowRedirect(target) {
            failure = .redirectRefused(host: target.host ?? target.absoluteString)
            completionHandler(nil)
            task.cancel()
            return
        }
        completionHandler(request)
    }

    func urlSession(
        _ session: URLSession,
        dataTask: URLSessionDataTask,
        didReceive response: URLResponse,
        completionHandler: @escaping (URLSession.ResponseDisposition) -> Void
    ) {
        if response.expectedContentLength > Int64(maxBytes) {
            failure = .bodyTooLarge(limit: maxBytes)
            completionHandler(.cancel)
            return
        }
        completionHandler(.allow)
    }

    func urlSession(_ session: URLSession, dataTask: URLSessionDataTask, didReceive data: Data) {
        guard failure == nil else { return }
        if body.count + data.count > maxBytes {
            failure = .bodyTooLarge(limit: maxBytes)
            body.removeAll()
            dataTask.cancel()
            return
        }
        body.append(data)
    }

    func urlSession(_ session: URLSession, task: URLSessionTask, didCompleteWithError error: Error?) {
        lock.lock()
        let continuation = self.continuation
        self.continuation = nil
        lock.unlock()
        guard let continuation else { return }
        if let failure {
            continuation.resume(throwing: failure)
        } else if let error {
            continuation.resume(throwing: error)
        } else if let response = task.response {
            continuation.resume(returning: (body, response))
        } else {
            continuation.resume(throwing: URLError(.badServerResponse))
        }
    }
}
