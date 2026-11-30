import Combine
import Foundation

@MainActor
final class MarketModel: ObservableObject {
    @Published var addressText: String {
        didSet {
            if addressText != oldValue {
                connected = nil
                deviceMessage = nil
            }
        }
    }
    @Published private(set) var connected: Connection?
    @Published private(set) var deviceProgress: String?
    @Published private(set) var deviceMessage: Message?
    @Published private(set) var catalog: ThemeCatalog?
    @Published private(set) var marketProgress: String?
    @Published private(set) var marketMessage: Message?
    @Published private var downloaded: [InstrumentTheme: Data] = [:]

    private let client: InstrumentThemeClient
    private let defaults: UserDefaults
    private static let savedAddress = "lastVerifiedDeviceAddress"

    init(client: InstrumentThemeClient, defaults: UserDefaults = .standard) {
        self.client = client
        self.defaults = defaults
        addressText = defaults.string(forKey: Self.savedAddress) ?? "192.168.4.1"
    }

    var activeName: String? {
        guard let active = connected?.active else { return nil }
        if active == InstrumentThemeClient.defaultTheme { return "默认仪表" }
        return catalog?.themes.first(where: { $0.id == active })?.displayName ?? active
    }

    func hasDownload(_ theme: InstrumentTheme) -> Bool {
        downloaded[theme] != nil
    }

    func connect() async {
        guard deviceProgress == nil else { return }
        connected = nil
        do {
            let address = try LocalDeviceAddress(addressText)
            await updateDevice(address, progress: "正在读取设备状态…") {
                try await self.client.activeTheme(on: address)
            }
        } catch {
            deviceMessage = .error(error.localizedDescription)
        }
    }

    func loadCatalog() async {
        guard marketProgress == nil else { return }
        marketProgress = "正在加载市场目录…"
        marketMessage = nil
        defer { marketProgress = nil }
        do {
            catalog = try await client.fetchCatalog()
        } catch is CancellationError {
        } catch {
            marketMessage = .error(error.localizedDescription)
        }
    }

    func download(_ theme: InstrumentTheme) async {
        guard marketProgress == nil, let catalog else { return }
        marketProgress = "正在下载并校验 \(theme.displayName)…"
        marketMessage = nil
        defer { marketProgress = nil }
        do {
            downloaded[theme] = try await client.download(theme, from: catalog)
            marketMessage = .success("已下载并校验 \(theme.displayName)。")
        } catch {
            marketMessage = .error(error.localizedDescription)
        }
    }

    func apply(_ theme: InstrumentTheme) async {
        guard deviceProgress == nil, let address = connected?.address, let package = downloaded[theme] else { return }
        await updateDevice(address, progress: "正在应用 \(theme.displayName)…", success: "已应用 \(theme.displayName)。") {
            try await self.client.apply(theme, package: package, to: address)
        }
    }

    func restore() async {
        guard deviceProgress == nil, let address = connected?.address else { return }
        await updateDevice(address, progress: "正在恢复默认仪表…", success: "已恢复默认仪表。") {
            try await self.client.restoreDefault(on: address)
        }
    }

    private func updateDevice(
        _ address: LocalDeviceAddress,
        progress: String,
        success: String? = nil,
        operation: () async throws -> String
    ) async {
        deviceProgress = progress
        deviceMessage = nil
        defer { deviceProgress = nil }
        do {
            let active = try await operation()
            addressText = address.displayName
            connected = Connection(address: address, active: active)
            defaults.set(address.displayName, forKey: Self.savedAddress)
            if let success { deviceMessage = .success(success) }
        } catch {
            // 写入可能已经到达设备。重新读取状态后再允许下一次写入。
            connected = nil
            deviceMessage = .error(deviceError(error))
        }
    }

    private func deviceError(_ error: Error) -> String {
        if let urlError = error as? URLError {
            if urlError.code == .appTransportSecurityRequiresSecureConnection {
                return "iOS 阻止了设备的 HTTP 连接。请检查应用的局域网配置。"
            }
            return "无法连接设备。请确认 Wi-Fi、设备地址和 iOS 设置中的本地网络权限。"
        }
        return error.localizedDescription
    }

    struct Connection {
        let address: LocalDeviceAddress
        let active: String
    }

    enum Message {
        case success(String)
        case error(String)
    }
}
