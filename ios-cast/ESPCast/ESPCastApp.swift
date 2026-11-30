import SwiftUI

@main
@MainActor
struct ESPCastApp: App {
    @StateObject private var model = MarketModel(client: .live)

    var body: some Scene {
        WindowGroup {
            VehicleSettingsView(model: model)
        }
    }
}

@MainActor
private struct VehicleSettingsView: View {
    @ObservedObject var model: MarketModel

    var body: some View {
        NavigationStack {
            List {
                Section("车辆设置") {
                    NavigationLink {
                        MarketView(model: model)
                    } label: {
                        Label("仪表主题", systemImage: "speedometer")
                    }
                }
            }
            .listStyle(.insetGrouped)
            .navigationTitle("两轮智控")
        }
    }
}

@MainActor
private struct MarketView: View {
    @ObservedObject var model: MarketModel
    @FocusState private var editingAddress: Bool

    var body: some View {
        Form {
            deviceSection
            marketSection
        }
        .navigationTitle("仪表主题市场")
        .navigationBarTitleDisplayMode(.inline)
        .task {
            if model.catalog == nil {
                await model.loadCatalog()
            }
        }
    }

    private var deviceSection: some View {
        Section {
            TextField("设备 IPv4 地址，可附带端口", text: $model.addressText)
                .keyboardType(.numbersAndPunctuation)
                .textContentType(.URL)
                .textInputAutocapitalization(.never)
                .autocorrectionDisabled()
                .focused($editingAddress)
                .submitLabel(.go)
                .onSubmit(connect)
                .disabled(model.deviceProgress != nil)

            Button(model.connected == nil ? "连接设备" : "刷新设备状态", action: connect)
                .disabled(model.deviceProgress != nil)

            LabeledContent("当前主题", value: model.activeName ?? "未连接")

            if let progress = model.deviceProgress { ProgressView(progress) }
            if let message = model.deviceMessage { status(message) }

            Button("恢复默认仪表") { Task { await model.restore() } }
                .disabled(model.deviceProgress != nil || model.connected == nil ||
                          model.connected?.active == InstrumentThemeClient.defaultTheme)
        } header: {
            Text("ESP 设备")
        } footer: {
            Text("请在 iOS 设置中连接 ESP 热点，或连接与 ESP 相同的 Wi-Fi。直连热点通常无法上网，可先在有网时下载主题，再切换 Wi-Fi 并应用。")
        }
    }

    private var marketSection: some View {
        Section("可用主题") {
            Button("刷新市场目录") { Task { await model.loadCatalog() } }
                .disabled(model.marketProgress != nil)
            if let progress = model.marketProgress { ProgressView(progress) }
            if let message = model.marketMessage { status(message) }
            if let catalog = model.catalog {
                if catalog.themes.isEmpty { Text("市场暂无可用主题。") }
                ForEach(catalog.themes) { theme in
                    themeRow(theme)
                }
            }
        }
    }

    private func themeRow(_ theme: InstrumentTheme) -> some View {
        VStack(alignment: .leading, spacing: 8) {
            Text(theme.displayName).font(.headline)
            if model.connected?.active == theme.id {
                Label("使用中", systemImage: "checkmark.circle").foregroundStyle(Color.accentColor)
            } else if model.hasDownload(theme) {
                Label("已下载", systemImage: "checkmark.circle").foregroundStyle(.secondary)
            }
            if model.hasDownload(theme) {
                Button("应用到设备") { Task { await model.apply(theme) } }
                    .buttonStyle(.bordered)
                    .disabled(model.connected == nil || model.deviceProgress != nil || model.connected?.active == theme.id)
            } else {
                Button("下载主题") { Task { await model.download(theme) } }
                    .buttonStyle(.bordered)
                    .disabled(model.marketProgress != nil)
            }
        }
        .padding(.vertical, 4)
    }

    private func status(_ message: MarketModel.Message) -> some View {
        switch message {
        case let .success(text):
            return Label(text, systemImage: "checkmark.circle").foregroundStyle(Color.secondary)
        case let .error(text):
            return Label(text, systemImage: "exclamationmark.circle").foregroundStyle(Color.red)
        }
    }

    private func connect() {
        editingAddress = false
        Task { await model.connect() }
    }
}
