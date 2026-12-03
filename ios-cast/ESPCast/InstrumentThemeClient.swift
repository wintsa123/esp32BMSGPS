import Foundation
#if canImport(FoundationNetworking)
import FoundationNetworking
#endif

struct LocalDeviceAddress: Equatable, Sendable {
    let host: String
    let port: Int?

    var displayName: String { port.map { "\(host):\($0)" } ?? host }

    init(_ input: String) throws {
        var address = input.trimmingCharacters(in: .whitespacesAndNewlines)
        if address.hasPrefix("http://") { address.removeFirst("http://".count) }
        if address.hasSuffix("/") { address.removeLast() }

        let fields = address.split(separator: ":", omittingEmptySubsequences: false)
        guard (1...2).contains(fields.count) else { throw ThemeError.invalidAddress }
        let hostFields = fields[0].split(separator: ".", omittingEmptySubsequences: false)
        let octets = hostFields
            .compactMap { Self.decimal($0, maxDigits: 3, range: 0...255) }
        guard hostFields.count == 4,
              octets.count == 4 else { throw ThemeError.invalidAddress }
        let first = octets[0]
        let second = octets[1]
        guard first == 10 || (first == 172 && (16...31).contains(second)) ||
              (first == 192 && second == 168) || (first == 169 && second == 254) else {
            throw ThemeError.invalidAddress
        }

        if fields.count == 2 {
            guard let value = Self.decimal(fields[1], maxDigits: 5, range: 1...65535) else {
                throw ThemeError.invalidAddress
            }
            port = value
        } else {
            port = nil
        }
        host = octets.map(String.init).joined(separator: ".")
    }

    func themeRequest() throws -> URLRequest {
        var url = URLComponents()
        url.scheme = "http"
        url.host = host
        url.port = port
        url.path = "/api/instrument-theme"
        guard let endpoint = url.url else { throw ThemeError.invalidAddress }
        return URLRequest(url: endpoint, cachePolicy: .reloadIgnoringLocalCacheData)
    }

    private static func decimal(_ value: Substring, maxDigits: Int, range: ClosedRange<Int>) -> Int? {
        guard (1...maxDigits).contains(value.utf8.count),
              value.utf8.allSatisfy({ (48...57).contains($0) }),
              let number = Int(value), range.contains(number), String(number) == value else { return nil }
        return number
    }
}

struct InstrumentTheme: Decodable, Hashable, Identifiable, Sendable {
    let id: String
    let nameZh: String
    let nameEn: String
    let file: String
    let sha256: String

    var displayName: String { nameZh.trimmingCharacters(in: .whitespacesAndNewlines) }

    fileprivate static let idPattern = #"\A[a-z0-9-]{1,12}\z"#

    fileprivate var isValid: Bool {
        id != InstrumentThemeClient.defaultTheme && id.matches(Self.idPattern) &&
        (1...120).contains(displayName.utf16.count) &&
        (1...120).contains(nameEn.trimmingCharacters(in: .whitespacesAndNewlines).utf16.count) &&
        file.matches(#"\A[A-Za-z0-9][A-Za-z0-9_-]{0,63}\.bmst\z"#) &&
        sha256.matches(#"\A[A-Fa-f0-9]{64}\z"#)
    }
}

enum MarketSource: CaseIterable, Sendable {
    case cloudflare
    case github

    var catalogURL: URL {
        switch self {
        case .cloudflare:
            return URL(string: "https://fuckbms.com/instrument-themes/catalog.json")!
        case .github:
            return URL(string: "https://raw.githubusercontent.com/wintsa123/espBmsSetting/main/public/instrument-themes/catalog.json")!
        }
    }
}

struct ThemeCatalog: Sendable {
    let source: MarketSource
    let themes: [InstrumentTheme]

    init(data: Data, source: MarketSource) throws {
        let document = try? JSONDecoder().decode(Document.self, from: data)
        guard let document, document.schema == 1,
              document.themes.allSatisfy(\.isValid),
              Set(document.themes.map(\.id)).count == document.themes.count else {
            throw ThemeError.invalidCatalog
        }
        self.source = source
        themes = document.themes
    }

    private struct Document: Decodable {
        let schema: Int
        let themes: [InstrumentTheme]
    }
}

enum ThemeError: LocalizedError, Equatable {
    case invalidAddress
    case invalidCatalog
    case invalidPackage
    case invalidResponse
    case wrongActiveTheme(expected: String, actual: String)
    case responseTooLarge
    case catalogUnavailable
    case http(Int)

    var errorDescription: String? {
        switch self {
        case .invalidAddress:
            return "请输入局域网 IPv4 地址，可附带端口。"
        case .invalidCatalog:
            return "仪表市场目录格式无效。"
        case .invalidPackage:
            return "主题包格式无效或 SHA-256 校验失败。请重新下载。"
        case .invalidResponse:
            return "ESP 返回了无法识别的响应。"
        case let .wrongActiveTheme(expected, actual):
            return "要切换到 \(expected)，设备报告当前主题为 \(actual)。"
        case .responseTooLarge:
            return "响应超出大小限制。"
        case .catalogUnavailable:
            return "暂时无法读取仪表市场。请检查互联网连接后重试。"
        case let .http(status):
            switch status {
            case 400: return "请求被拒绝（HTTP 400）。"
            case 404: return "接口或资源不存在（HTTP 404）。请检查设备固件版本。"
            case 415: return "设备拒绝了主题包请求格式（HTTP 415）。"
            case 503: return "设备暂时无法保存主题（HTTP 503）。请稍后重试。"
            default: return "请求失败（HTTP \(status)）。"
            }
        }
    }
}

struct InstrumentThemeClient: Sendable {
    typealias Transport = @Sendable (URLRequest, Int) async throws -> Data
    typealias Digest = @Sendable (Data) -> String

    static let defaultTheme = "default"
    static let packageBytes = 32
    private let marketRequest: Transport
    private let lanRequest: Transport
    private let digest: Digest

    init(marketRequest: @escaping Transport, lanRequest: @escaping Transport, digest: @escaping Digest) {
        self.marketRequest = marketRequest
        self.lanRequest = lanRequest
        self.digest = digest
    }

    func fetchCatalog() async throws -> ThemeCatalog {
        for source in MarketSource.allCases {
            try Task.checkCancellation()
            do {
                let data = try await marketRequest(URLRequest(url: source.catalogURL), 64 * 1024)
                return try ThemeCatalog(data: data, source: source)
            } catch {
                try Task.checkCancellation()
            }
        }
        throw ThemeError.catalogUnavailable
    }

    func download(_ theme: InstrumentTheme, from catalog: ThemeCatalog) async throws -> Data {
        guard catalog.themes.contains(theme) else { throw ThemeError.invalidCatalog }
        let url = catalog.source.catalogURL.deletingLastPathComponent().appendingPathComponent(theme.file)
        let data = try await marketRequest(URLRequest(url: url), Self.packageBytes)
        try verify(data, for: theme)
        return data
    }

    func activeTheme(on address: LocalDeviceAddress) async throws -> String {
        try await deviceRequest(address, payload: nil)
    }

    func apply(_ theme: InstrumentTheme, package: Data, to address: LocalDeviceAddress) async throws -> String {
        try verify(package, for: theme)
        return try await changeTheme(on: address, payload: package, expected: theme.id)
    }

    func restoreDefault(on address: LocalDeviceAddress) async throws -> String {
        try await changeTheme(on: address, payload: Data(), expected: Self.defaultTheme)
    }

    private func verify(_ data: Data, for theme: InstrumentTheme) throws {
        guard theme.isValid, data.count == Self.packageBytes else { throw ThemeError.invalidPackage }
        let bytes = Array(data)
        let id = Array(theme.id.utf8)
        let paddedID = id + Array(repeating: UInt8(0), count: 12 - id.count)
        let duration = Int(bytes[6]) | (Int(bytes[7]) << 8)
        let background = bytes[20..<23]
        guard bytes.prefix(5).elementsEqual([0x42, 0x4d, 0x53, 0x54, 1]),
              bytes[5] == 1 || bytes[5] == 2, (500...5000).contains(duration),
              bytes[8..<20].elementsEqual(paddedID),
              [23, 26, 29].allSatisfy({ !bytes[$0..<($0 + 3)].elementsEqual(background) }),
              digest(data) == theme.sha256.lowercased() else { throw ThemeError.invalidPackage }
    }

    private func changeTheme(on address: LocalDeviceAddress, payload: Data, expected: String) async throws -> String {
        let active = try await deviceRequest(address, payload: payload)
        guard active == expected else { throw ThemeError.wrongActiveTheme(expected: expected, actual: active) }
        return active
    }

    private func deviceRequest(_ address: LocalDeviceAddress, payload: Data?) async throws -> String {
        var request = try address.themeRequest()
        request.httpMethod = "GET"
        if let payload {
            request.httpMethod = "POST"
            request.setValue("application/octet-stream", forHTTPHeaderField: "Content-Type")
            request.httpBody = payload
        }
        let data = try await lanRequest(request, 2 * 1024)
        guard let response = try? JSONDecoder().decode(DeviceReply.self, from: data),
              response.active.matches(InstrumentTheme.idPattern) else { throw ThemeError.invalidResponse }
        return response.active
    }

    private struct DeviceReply: Decodable {
        let active: String
    }
}

private extension String {
    func matches(_ pattern: String) -> Bool {
        range(of: pattern, options: .regularExpression) != nil
    }
}
