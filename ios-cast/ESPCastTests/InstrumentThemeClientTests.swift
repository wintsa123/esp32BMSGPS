import Foundation
import XCTest
@testable import ESPCast

final class InstrumentThemeClientTests: XCTestCase {
    func testPrivateAddressRangesAndOptionalPort() throws {
        for value in ["10.0.0.1", "172.16.0.1", "172.31.255.254", "192.168.4.1", "169.254.1.1"] {
            XCTAssertEqual(try LocalDeviceAddress(value).displayName, value)
        }
        let address = try LocalDeviceAddress("  http://192.168.4.1:65535/\n")
        XCTAssertEqual(address.displayName, "192.168.4.1:65535")
        let request = try address.themeRequest()
        XCTAssertEqual(request.url?.absoluteString, "http://192.168.4.1:65535/api/instrument-theme")
    }

    func testUnsafeOrAmbiguousAddressesAreRejected() {
        let invalid = [
            "", "example.com", "esp.local", "8.8.8.8", "100.64.0.1", "127.0.0.1", "172.15.0.1",
            "172.32.0.1", "169.253.0.1", "192.169.0.1", "[::ffff:192.168.4.1]", "http://192.168.4.1@8.8.8.8",
            "https://192.168.4.1", "192.168.4.1:0", "192.168.4.1:65536", "192.168.4.1:",
            "192.168.4.1/private", "192.168.4.1//", "192.168.4.1?target=x", "192.168.4.1#x",
            "192.168.004.1", "192.168.4.1.", "192.168.4.256", "192.168.4.1%2f", "3232236545"
        ]
        for value in invalid {
            XCTAssertThrowsError(try LocalDeviceAddress(value), value)
        }
    }

    func testCatalogFallbackBindsDownloadToSuccessfulSource() async throws {
        let package = samplePackage()
        let document = try catalogJSON(digest: InstrumentThemeClient.sha256(package))
        let record = RequestRecord()
        let client = makeClient(market: { request, limit in
            await record.append(request, limit: limit)
            switch (request.url?.host, request.url?.lastPathComponent) {
            case ("fuckbms.com", "catalog.json"): throw ThemeError.http(404)
            case ("raw.githubusercontent.com", "catalog.json"): return document
            case ("raw.githubusercontent.com", "test-theme.bmst"): return package
            default: throw ThemeError.invalidResponse
            }
        })

        let catalog = try await client.fetchCatalog()
        XCTAssertEqual(catalog.source, .github)
        let theme = try XCTUnwrap(catalog.themes.first)
        let download = try await client.download(theme, from: catalog)
        XCTAssertEqual(download, package)
        let calls = await record.calls
        XCTAssertEqual(calls.map(\.limit), [65536, 65536, 32])
        XCTAssertTrue(calls.allSatisfy { $0.request.url?.scheme == "https" })
        XCTAssertEqual(calls.last?.request.url?.path, "/wintsa123/espBmsSetting/main/public/instrument-themes/test-theme.bmst")
    }

    func testCatalogRejectsPathsDuplicateIDsAndMalformedHashes() throws {
        let hash = String(repeating: "a", count: 64)
        for file in ["../test.bmst", "https://example.com/test.bmst", "test.bmst\n", "test%2fbmst"] {
            XCTAssertThrowsError(try ThemeCatalog(data: catalogJSON(file: file, digest: hash), source: .github), file)
        }
        XCTAssertThrowsError(try ThemeCatalog(data: catalogJSON(digest: "missing"), source: .github))
        XCTAssertThrowsError(try ThemeCatalog(data: catalogJSON(digest: hash, copies: 2), source: .github))
    }

    func testGetApplyAndRestoreUseFirmwareContract() async throws {
        let package = samplePackage()
        let data = try catalogJSON(digest: InstrumentThemeClient.sha256(package))
        let theme = try XCTUnwrap(ThemeCatalog(data: data, source: .github).themes.first)
        let record = RequestRecord()
        let client = makeClient(lan: { request, limit in
            await record.append(request, limit: limit)
            return request.httpBody == package ? Data(#"{"active":"test-theme"}"#.utf8) : Data(#"{"active":"default"}"#.utf8)
        })
        let address = try LocalDeviceAddress("192.168.4.1:8080")
        let before = try await client.activeTheme(on: address)
        let applied = try await client.apply(theme, package: package, to: address)
        let restored = try await client.restoreDefault(on: address)
        XCTAssertEqual([before, applied, restored], ["default", "test-theme", "default"])
        let calls = await record.calls
        XCTAssertEqual(calls.map(\.limit), [2048, 2048, 2048])
        XCTAssertEqual(calls.map { $0.request.httpMethod }, ["GET", "POST", "POST"])
        for call in calls {
            XCTAssertEqual(call.request.url?.absoluteString, "http://192.168.4.1:8080/api/instrument-theme")
            XCTAssertNil(call.request.value(forHTTPHeaderField: "Origin"))
        }
        XCTAssertNil(calls[0].request.httpBody)
        XCTAssertEqual(calls[1].request.httpBody, package)
        XCTAssertEqual(calls[2].request.httpBody, Data())
        for call in calls.dropFirst() {
            XCTAssertEqual(call.request.value(forHTTPHeaderField: "Content-Type"), "application/octet-stream")
        }
    }

    func testCorruptAndMismatchedPackagesFailBeforeUpload() async throws {
        let package = samplePackage()
        let original = try catalogJSON(digest: InstrumentThemeClient.sha256(package))
        let catalog = try ThemeCatalog(data: original, source: .github)
        let theme = try XCTUnwrap(catalog.themes.first)
        let record = RequestRecord()
        let client = makeClient(market: { _, _ in
            var corrupt = package
            corrupt[31] ^= 1
            return corrupt
        }, lan: { request, limit in
            await record.append(request, limit: limit)
            throw ThemeError.invalidResponse
        })
        do {
            _ = try await client.download(theme, from: catalog)
            XCTFail("应拒绝散列不符的包")
        } catch {
            XCTAssertEqual(error as? ThemeError, .invalidPackage)
        }
        for index in [4, 5, 8] {
            var invalid = package
            invalid[index] = 0
            let metadata = try catalogJSON(digest: InstrumentThemeClient.sha256(invalid))
            let matchingHash = try XCTUnwrap(ThemeCatalog(data: metadata, source: .github).themes.first)
            do {
                let address = try LocalDeviceAddress("192.168.4.1")
                _ = try await client.apply(matchingHash, package: invalid, to: address)
                XCTFail("应拒绝格式不符的包")
            } catch {
                XCTAssertEqual(error as? ThemeError, .invalidPackage)
            }
        }
        let requests = await record.calls
        XCTAssertTrue(requests.isEmpty)
    }

    func testDeviceMustReturnExpectedActiveTheme() async throws {
        let client = makeClient(lan: { _, _ in Data(#"{"active":"other"}"#.utf8) })
        let address = try LocalDeviceAddress("192.168.4.1")
        do {
            _ = try await client.restoreDefault(on: address)
            XCTFail("应拒绝设备返回的非预期主题")
        } catch {
            XCTAssertEqual(error as? ThemeError, .wrongActiveTheme(expected: "default", actual: "other"))
        }
    }

    func testSHA256KnownVector() {
        XCTAssertEqual(InstrumentThemeClient.sha256(Data("abc".utf8)),
                       "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad")
    }

    private func makeClient(
        market: @escaping InstrumentThemeClient.Transport = { _, _ in throw ThemeError.invalidResponse },
        lan: @escaping InstrumentThemeClient.Transport = { _, _ in throw ThemeError.invalidResponse }
    ) -> InstrumentThemeClient {
        InstrumentThemeClient(marketRequest: market, lanRequest: lan, digest: { InstrumentThemeClient.sha256($0) })
    }

    private func samplePackage() -> Data {
        let id = Array("test-theme".utf8) + [0, 0]
        let colors: [UInt8] = [0, 0, 0, 255, 255, 255, 0, 200, 0, 255, 0, 0]
        return Data([0x42, 0x4d, 0x53, 0x54, 1, 1, 0xe8, 0x03] + id + colors)
    }

    private func catalogJSON(file: String = "test-theme.bmst", digest: String, copies: Int = 1) throws -> Data {
        let theme = ["id": "test-theme", "nameZh": "测试主题", "nameEn": "Test theme", "file": file, "sha256": digest]
        return try JSONSerialization.data(withJSONObject: ["schema": 1, "themes": Array(repeating: theme, count: copies)])
    }
}

private actor RequestRecord {
    struct Call: Sendable {
        let request: URLRequest
        let limit: Int
    }

    private(set) var calls: [Call] = []

    func append(_ request: URLRequest, limit: Int) {
        calls.append(Call(request: request, limit: limit))
    }
}
