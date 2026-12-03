import CryptoKit
import Foundation

extension InstrumentThemeClient {
    static let live = InstrumentThemeClient(
        marketRequest: ThemeSession(lan: false).fetch,
        lanRequest: ThemeSession(lan: true).fetch,
        digest: { InstrumentThemeClient.sha256($0) }
    )

    static func sha256(_ data: Data) -> String {
        SHA256.hash(data: data).map { String(format: "%02x", $0) }.joined()
    }
}

private final class ThemeSession: Sendable {
    private let session: URLSession

    init(lan: Bool) {
        let configuration = URLSessionConfiguration.ephemeral
        configuration.urlCache = nil
        configuration.httpCookieStorage = nil
        configuration.urlCredentialStorage = nil
        configuration.requestCachePolicy = .reloadIgnoringLocalCacheData
        configuration.timeoutIntervalForRequest = lan ? 8 : 12
        configuration.timeoutIntervalForResource = 20
        configuration.allowsCellularAccess = !lan
        if lan {
            configuration.waitsForConnectivity = true
            configuration.connectionProxyDictionary = [:]
        }
        session = URLSession(configuration: configuration, delegate: NoRedirects(), delegateQueue: nil)
    }

    func fetch(_ request: URLRequest, limit: Int) async throws -> Data {
        let (body, response) = try await session.bytes(for: request)
        guard let http = response as? HTTPURLResponse else {
            body.task.cancel()
            throw ThemeError.invalidResponse
        }
        guard http.statusCode == 200 else {
            body.task.cancel()
            throw ThemeError.http(http.statusCode)
        }
        guard response.expectedContentLength <= Int64(limit) else {
            body.task.cancel()
            throw ThemeError.responseTooLarge
        }

        var data = Data()
        for try await byte in body {
            guard data.count < limit else {
                body.task.cancel()
                throw ThemeError.responseTooLarge
            }
            data.append(byte)
        }
        return data
    }
}

private final class NoRedirects: NSObject, URLSessionTaskDelegate {
    func urlSession(
        _ session: URLSession,
        task: URLSessionTask,
        willPerformHTTPRedirection response: HTTPURLResponse,
        newRequest request: URLRequest,
        completionHandler: @escaping @Sendable (URLRequest?) -> Void
    ) {
        completionHandler(nil)
    }
}
