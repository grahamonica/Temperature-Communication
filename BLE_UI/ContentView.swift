//
//  ContentView.swift
//  BLE_UI
//
//  Created by Monica Graham on 2/4/26.
//

import SwiftUI
import Combine
import CoreBluetooth
import UniformTypeIdentifiers
#if canImport(ZIPFoundation)
import ZIPFoundation
#endif
import Foundation
#if canImport(UIKit)
import UIKit
#endif

struct ContentView: View {
    @StateObject private var ble = BLEManager()
    @State private var activeBits: Set<Int> = []
    @State private var latencies: [LatencySample] = []
    @State private var importInfo: ImportStatus = .idle
    @State private var showImporter = false
    @State private var depthImageName: String?
    @State private var photoImageName: String?
    @State private var touchBytes: [UInt8] = Array(repeating: 0, count: 8)
    @State private var debugRegs: [UInt8] = Array(repeating: 0, count: 16)
    @State private var debugLogs: [String] = []
    
    private let columns = 8
    private let rows = 8
    private let dividerRow = 2  // line sits under this row (0-based)
    
    private enum Palette {
        static let accent = Color(red: 0.24, green: 0.83, blue: 0.98)
        static let hot = Color(red: 0.99, green: 0.36, blue: 0.55)
        static let card = Color.white.opacity(0.08)
        static let gridOff = Color(red: 0.08, green: 0.09, blue: 0.12)
    }
    
    private var cosmicBackground: some View {
        ZStack {
            LinearGradient(colors: [Color.black, Color(red: 0.04, green: 0.07, blue: 0.13)],
                           startPoint: .top,
                           endPoint: .bottom)
                .ignoresSafeArea()
            
            RadialGradient(colors: [Palette.accent.opacity(0.4), .clear],
                           center: .topLeading,
                           startRadius: 40,
                           endRadius: 320)
                .ignoresSafeArea()
            
            RadialGradient(colors: [Palette.hot.opacity(0.3), .clear],
                           center: .bottomTrailing,
                           startRadius: 60,
                           endRadius: 360)
                .ignoresSafeArea()
        }
    }
    
    var body: some View {
        ZStack {
            cosmicBackground
            
            TabView {
                ScrollView {
                    VStack(spacing: 20) {
                        connectionBanner
                            .glassCard()
                        
                        gridSection
                            .glassCard()
                        
                        bitReadout
                            .glassCard()
                    }
                    .padding(.horizontal)
                    .padding(.top, 16)
                    .padding(.bottom, 10)
                }
                .tabItem {
                    Image(systemName: "dot.square")
                    Text("Matrix")
                }
                
                LatencyLogView(latencies: latencies)
                    .tabItem {
                        Image(systemName: "speedometer")
                        Text("Latency")
                    }
                
                UploadView(importInfo: $importInfo,
                           depthImageName: $depthImageName,
                           photoImageName: $photoImageName) {
                    showImporter = true
                }
                .tabItem {
                    Image(systemName: "tray.and.arrow.down")
                    Text("Upload")
                }
                
                TouchView(touchBytes: touchBytes)
                    .tabItem {
                        Image(systemName: "hand.tap")
                        Text("Touch")
                    }
                
                DebugRegsView(regs: debugRegs)
                    .tabItem {
                        Image(systemName: "ladybug")
                        Text("Debug")
                    }
                
                DebugLogView(logs: debugLogs)
                    .tabItem {
                        Image(systemName: "terminal")
                        Text("Logs")
                    }
            }
        }
        .accentColor(Palette.accent)
        .preferredColorScheme(.dark)
        .onReceive(ble.latencyPublisher) { sample in
            latencies.append(sample)
        }
        .onReceive(ble.touchPublisher) { bytes in
            touchBytes = bytes
        }
        .onReceive(ble.debugPublisher) { regs in
            debugRegs = regs
        }
        .onReceive(ble.logPublisher) { line in
            debugLogs.append(line)
        }
        .fileImporter(
            isPresented: $showImporter,
            allowedContentTypes: [.data, .plainText, .image, .zip],
            allowsMultipleSelection: true
        ) { result in
            switch result {
            case .success(let urls):
                handleImports(urls: Array(urls.prefix(2)))
            case .failure(let error):
                importInfo = .failure(error.localizedDescription)
            }
        }
    }
    
    // MARK: - Header
    
    private var connectionBanner: some View {
        HStack(spacing: 16) {
            ZStack {
                Circle()
                    .fill(Palette.card.opacity(0.5))
                    .frame(width: 48, height: 48)
                    .overlay(
                        Circle()
                            .stroke(LinearGradient(colors: [Palette.accent, Palette.hot], startPoint: .topLeading, endPoint: .bottomTrailing), lineWidth: 2)
                    )
                Circle()
                    .fill(ble.isConnected ? Palette.accent : Palette.hot)
                    .frame(width: 12, height: 12)
            }
            
            VStack(alignment: .leading, spacing: 4) {
                Text("BLE Matrix")
                    .font(.title3.bold())
                Text(ble.statusText)
                    .foregroundStyle(.secondary)
                    .font(.callout)
            }
            
            Spacer()
            
            Button {
                handleConnectTapped()
            } label: {
                HStack(spacing: 8) {
                    Image(systemName: ble.isConnected ? "bolt.horizontal.fill" : "antenna.radiowaves.left.and.right")
                        .symbolEffect(.bounce.up.byLayer, value: ble.isConnected)
                    if ble.isConnecting {
                        ProgressView()
                            .tint(.white)
                    } else {
                        Text(ble.isConnected ? "Disconnect" : "Connect")
                            .fontWeight(.semibold)
                    }
                }
                .padding(.horizontal, 14)
                .padding(.vertical, 10)
                .background(
                    LinearGradient(colors: [Palette.accent, Palette.hot],
                                   startPoint: .topLeading,
                                   endPoint: .bottomTrailing)
                )
                .clipShape(Capsule())
                .shadow(color: Palette.accent.opacity(0.45), radius: 14, y: 6)
            }
            .buttonStyle(.plain)
            .disabled(ble.isConnecting)
        }
    }
    
    // MARK: - Grid
    
    private var gridSection: some View {
        GeometryReader { geo in
            let gridSize = min(geo.size.width, 360)
            let cell = gridSize / CGFloat(columns)
            
            ZStack(alignment: .topLeading) {
                connectionLines(size: gridSize, cell: cell)
                
                VStack(spacing: 0) {
                    ForEach(0..<rows, id: \.self) { row in
                        HStack(spacing: 0) {
                            ForEach(0..<columns, id: \.self) { col in
                                let index = row * columns + col
                                let isOn = activeBits.contains(index)
                                
                                Circle()
                                    .fill(isOn ? Color.red : Color.black)
                                    .frame(width: cell * 0.6, height: cell * 0.6)
                                    .overlay(
                                        Circle()
                                            .stroke(Color.black, lineWidth: 1.2)
                                    )
                                    .frame(width: cell, height: cell, alignment: .center)
                                    .contentShape(Rectangle())
                                    .onTapGesture {
                                        handleTap(row: row, col: col)
                                    }
                            }
                        }
                    }
                }
                .frame(width: gridSize, height: gridSize, alignment: .topLeading)
                
                // Divider under third row
                Rectangle()
                    .fill(Color.secondary.opacity(0.5))
                    .frame(width: gridSize, height: 2)
                    .position(x: gridSize / 2, y: cell * (CGFloat(dividerRow) + 1))
                    .allowsHitTesting(false)
            }
            .frame(width: gridSize, height: gridSize, alignment: .topLeading)
            .padding(.vertical, 8)
            .frame(maxWidth: .infinity, alignment: .center)
        }
        .frame(height: 380)
    }
    
    // Draw pale red lines between adjacent lit points in the same region
    private func connectionLines(size: CGFloat, cell: CGFloat) -> some View {
        Canvas { context, _ in
            let stroke = StrokeStyle(lineWidth: 3, lineCap: .round)
            let color = Color.red.opacity(0.35)
            
            for col in 0..<(columns - 1) {
                if let upperA = activeIndex(in: col, upper: true),
                   let upperB = activeIndex(in: col + 1, upper: true) {
                    let p1 = centerPoint(for: upperA, cell: cell)
                    let p2 = centerPoint(for: upperB, cell: cell)
                    var path = Path()
                    path.move(to: p1)
                    path.addLine(to: p2)
                    context.stroke(path, with: .color(color), style: stroke)
                }
                
                if let lowerA = activeIndex(in: col, upper: false),
                   let lowerB = activeIndex(in: col + 1, upper: false) {
                    let p1 = centerPoint(for: lowerA, cell: cell)
                    let p2 = centerPoint(for: lowerB, cell: cell)
                    var path = Path()
                    path.move(to: p1)
                    path.addLine(to: p2)
                    context.stroke(path, with: .color(color), style: stroke)
                }
            }
        }
        .frame(width: size, height: size, alignment: .topLeading)
        .allowsHitTesting(false)
    }
    
    // MARK: - Bit readout
    
    private var bitReadout: some View {
        VStack(alignment: .leading, spacing: 8) {
            HStack(spacing: 8) {
                Text("Bits 0→63:")
                    .font(.headline)
                Spacer()
                TransmitLED(isBlinking: ble.isTransmitting)
                Text(ble.isTransmitting ? "Transmitting…" : "Idle")
                    .font(.subheadline)
                    .foregroundColor(.secondary)
            }
            
            Text(binaryString)
                .font(.system(.body, design: .monospaced))
                .textSelection(.enabled)
                .lineLimit(nil)
            
            HStack {
                Text("Hex:")
                    .font(.headline)
                Text(hexString)
                    .font(.system(.body, design: .monospaced))
                    .textSelection(.enabled)
            }
        }
        .padding(.top, 8)
    }
    
    // MARK: - Interaction
    
    private func handleTap(row: Int, col: Int) {
        let index = row * columns + col
        
        if activeBits.contains(index) {
            activeBits.remove(index)
            ble.refreshTransmitState()
            return
        }
        
        let isUpper = row <= dividerRow
        clearColumn(col, upper: isUpper)
        activeBits.insert(index)
        ble.refreshTransmitState()
        sendBitsToPeripheral()
    }

    private func handleConnectTapped() {
        ble.toggleConnection()
    }
    
    private func clearColumn(_ col: Int, upper: Bool) {
        let rowRange: ClosedRange<Int> = upper ? 0...dividerRow : (dividerRow + 1)...(rows - 1)
        for row in rowRange {
            let idx = row * columns + col
            activeBits.remove(idx)
        }
    }
    
    private func activeIndex(in column: Int, upper: Bool) -> Int? {
        let rowRange: ClosedRange<Int> = upper ? 0...dividerRow : (dividerRow + 1)...(rows - 1)
        for row in rowRange {
            let idx = row * columns + column
            if activeBits.contains(idx) {
                return idx
            }
        }
        return nil
    }
    
    private func centerPoint(for index: Int, cell: CGFloat) -> CGPoint {
        let row = index / columns
        let col = index % columns
        return CGPoint(x: cell * (CGFloat(col) + 0.5),
                       y: cell * (CGFloat(row) + 0.5))
    }
    
    // MARK: - Representations
    
    private var binaryString: String {
        (0..<(rows * columns))
            .map { activeBits.contains($0) ? "1" : "0" }
            .joined()
    }
    
    private var hexString: String {
        var value: UInt64 = 0
        for bit in activeBits {
            if bit < 64 { // guard against overflow, though grid is 64
                value |= (1 << UInt64(bit))
            }
        }
        return String(format: "0x%016llX", value)
    }
    
    private func currentValue() -> UInt64 {
        var value: UInt64 = 0
        for bit in activeBits where bit < 64 {
            value |= (1 << UInt64(bit))
        }
        return value
    }
    
    private func sendBitsToPeripheral() {
        let value = currentValue()
        ble.send(bits: value)
    }
    
    private func handleImports(urls: [URL]) {
        if urls.count == 0 { return }
        
        // If two image files selected, treat as depth/photo pair.
        if urls.count == 2,
           urls.allSatisfy({ $0.isLikelyImage }) {
            depthImageName = urls[0].lastPathComponent
            photoImageName = urls[1].lastPathComponent
            importInfo = .success("Loaded depth: \(depthImageName ?? "") & photo: \(photoImageName ?? "")")
            return
        }
        
        // If a zip was provided, try to extract two PNGs.
        if urls.count == 1, urls[0].hasItemConformingToZip {
            do {
                try handleZip(urls[0])
                return
            } catch {
                importInfo = .failure(error.localizedDescription)
                return
            }
        }
        
        // Fallback: single matrix file.
        if let url = urls.first {
            do {
                let data = try securedData(from: url)
                try applyImportedData(data)
                importInfo = .success(url.lastPathComponent)
            } catch {
                importInfo = .failure(error.localizedDescription)
            }
        }
    }
    
    private func applyImportedData(_ data: Data) throws {
        if data.count == 8 {
            // Raw 8-byte little-endian bitfield
            let value = data.withUnsafeBytes { $0.load(as: UInt64.self) }
            activeBits = bitsToSet(value)
            sendBitsToPeripheral()
            return
        }
        if let text = String(data: data, encoding: .utf8)?
            .trimmingCharacters(in: .whitespacesAndNewlines) {
            if text.count == 64, text.allSatisfy({ $0 == "0" || $0 == "1" }) {
                var bits: UInt64 = 0
                for (i, ch) in text.enumerated() where ch == "1" {
                    bits |= (1 << UInt64(i))
                }
                activeBits = bitsToSet(bits)
                sendBitsToPeripheral()
                return
            }
            if text.count == 16, let value = UInt64(text, radix: 16) {
                activeBits = bitsToSet(value)
                sendBitsToPeripheral()
                return
            }
        }
        throw ImportError.unsupportedFormat
    }
    
    private func bitsToSet(_ value: UInt64) -> Set<Int> {
        var set = Set<Int>()
        for i in 0..<64 {
            if (value & (1 << UInt64(i))) != 0 { set.insert(i) }
        }
        return set
    }
    
    // MARK: - ZIP extraction
    private func handleZip(_ url: URL) throws {
        let needsAccess = url.startAccessingSecurityScopedResource()
        defer { if needsAccess { url.stopAccessingSecurityScopedResource() } }
        
        let tmpDir = FileManager.default.temporaryDirectory.appendingPathComponent(UUID().uuidString)
        try FileManager.default.createDirectory(at: tmpDir, withIntermediateDirectories: true)
        
        var pngs: [URL] = []
        
        #if canImport(ZIPFoundation)
        if let archive = Archive(url: url, accessMode: .read) {
            for entry in archive where entry.path.lowercased().hasSuffix(".png") {
                let dest = tmpDir.appendingPathComponent((entry.path as NSString).lastPathComponent)
                try archive.extract(entry, to: dest)
                pngs.append(dest)
                if pngs.count == 2 { break }
            }
        }
        #endif
        
        guard pngs.count == 2 else { throw ImportError.zipMissingPNGs }
        depthImageName = pngs[0].lastPathComponent
        photoImageName = pngs[1].lastPathComponent
        importInfo = .success("Loaded depth: \(depthImageName ?? "") & photo: \(photoImageName ?? "")")
    }
}

// URL helper to test image conformance safely
private extension URL {
    var hasItemConformingToImage: Bool {
        guard let type = try? resourceValues(forKeys: [.contentTypeKey]).contentType else { return false }
        return type.conforms(to: .image)
    }
    
    var isLikelyImage: Bool {
        if hasItemConformingToImage { return true }
        let ext = pathExtension.lowercased()
        return ext == "png" || ext == "jpg" || ext == "jpeg" || ext == "heic" || ext == "heif" || ext == "tif" || ext == "tiff"
    }
    
    var hasItemConformingToZip: Bool {
        guard let type = try? resourceValues(forKeys: [.contentTypeKey]).contentType else { return false }
        return type.conforms(to: .zip)
    }
}
// MARK: - LED View

private struct TransmitLED: View {
    let isBlinking: Bool
    
    var body: some View {
        TimelineView(.periodic(from: .now, by: 0.6)) { timeline in
            let phase = timeline.date.timeIntervalSinceReferenceDate.truncatingRemainder(dividingBy: 1.2)
            let visible = isBlinking ? phase < 0.6 : false
            
            Circle()
                .fill(Color.red.opacity(visible ? 1 : 0.3))
                .frame(width: 12, height: 12)
                .overlay(Circle().stroke(Color.red, lineWidth: 1))
        }
    }
}

#Preview {
    ContentView()
}

// MARK: - Latency Model / View

struct LatencySample: Identifiable {
    let id = UUID()
    let sentAt: Date
    let receivedAt: Date
    var latencyMs: Double { receivedAt.timeIntervalSince(sentAt) * 1000 }
}

// MARK: - Upload View

enum ImportStatus {
    case idle
    case success(String)
    case failure(String)
}

enum ImportError: LocalizedError {
    case unsupportedFormat
    case zipNotSupported
    case zipMissingPNGs
    
    var errorDescription: String? {
        switch self {
        case .unsupportedFormat:
            return "Unsupported file format. Use matrix binary/hex/bits or two PNG images."
        case .zipNotSupported:
            return "Zip import requires ZIPFoundation. Add it via File > Add Packages… > https://github.com/weichsel/ZIPFoundation.git, then try again."
        case .zipMissingPNGs:
            return "Zip did not contain two PNG files. Please include exactly two PNGs (depth + photo)."
        }
    }
}

// Access security-scoped URL data safely
private func securedData(from url: URL) throws -> Data {
    let needsAccess = url.startAccessingSecurityScopedResource()
    defer {
        if needsAccess { url.stopAccessingSecurityScopedResource() }
    }
    return try Data(contentsOf: url)
}

struct UploadView: View {
    @Binding var importInfo: ImportStatus
    @Binding var depthImageName: String?
    @Binding var photoImageName: String?
    let onImport: () -> Void
    
    var body: some View {
        VStack(spacing: 16) {
            Text("Upload Matrix or Depth + Photo")
                .font(.title2.bold())
            Text("Matrix: 8-byte binary, 64-char binary string, or 16-char hex. Images: select depth map + matching photo (2 files).")
                .multilineTextAlignment(.center)
                .foregroundColor(.secondary)
            Button {
                onImport()
            } label: {
                Label("Choose File(s)", systemImage: "doc.badge.arrow.up")
            }
            .buttonStyle(.borderedProminent)
            
            if let depth = depthImageName, let photo = photoImageName {
                VStack(spacing: 4) {
                    Text("Depth map: \(depth)")
                    Text("Photo: \(photo)")
                }
                .font(.callout)
            }
            
            statusView
            Spacer()
        }
        .padding()
    }
    
    @ViewBuilder
    private var statusView: some View {
        switch importInfo {
        case .idle:
            Text("No file imported yet").foregroundColor(.secondary)
        case .success(let name):
            Label("Loaded \(name)", systemImage: "checkmark.circle.fill")
                .foregroundColor(.green)
        case .failure(let message):
            Label(message, systemImage: "xmark.octagon.fill")
                .foregroundColor(.red)
        }
    }
}

struct TouchView: View {
    let touchBytes: [UInt8] // 8 bytes, one per row
    
    var body: some View {
        VStack(spacing: 12) {
            Text("Current Touch Matrix")
                .font(.title2.bold())
            if touchBytes.count == 8 {
                VStack(alignment: .leading, spacing: 6) {
                    ForEach(0..<8, id: \.self) { row in
                        let byte = touchBytes[row]
                        HStack {
                            Text("Y\(row)")
                                .font(.body.monospaced())
                            Text(String(format: "0x%02X", byte))
                                .font(.body.monospaced())
                            Spacer()
                            HStack(spacing: 4) {
                                ForEach(0..<8, id: \.self) { col in
                                    Circle()
                                        .fill(((byte >> col) & 0x1) == 1 ? Color.green : Color.gray.opacity(0.3))
                                        .frame(width: 12, height: 12)
                                }
                            }
                        }
                    }
                }
                .padding()
                .background(.ultraThinMaterial)
                .clipShape(RoundedRectangle(cornerRadius: 10))
            } else {
                Text("No touch data received yet.")
                    .foregroundColor(.secondary)
            }
            Spacer()
        }
        .padding()
    }
}

struct DebugRegsView: View {
    let regs: [UInt8] // 16 bytes
    
    var body: some View {
        VStack(alignment: .leading, spacing: 12) {
            Text("Touch IC Registers (0x00-0x0F)")
                .font(.title2.bold())
            if regs.count == 16 {
                VStack(alignment: .leading, spacing: 4) {
                    ForEach(0..<16, id: \.self) { idx in
                        HStack {
                            Text(String(format: "0x%02X:", idx))
                                .font(.body.monospaced())
                            Text(String(format: "0x%02X", regs[idx]))
                                .font(.body.monospaced())
                        }
                    }
                }
                Button {
                    copyRegs()
                } label: {
                    Label("Copy Output", systemImage: "doc.on.doc")
                }
                .buttonStyle(.borderedProminent)
            } else {
                Text("No register data received yet.")
                    .foregroundColor(.secondary)
            }
            Spacer()
        }
        .padding()
    }
    
    private func copyRegs() {
        #if canImport(UIKit)
        let lines = regs.enumerated().map { String(format: "0x%02X: 0x%02X", $0.offset, $0.element) }
        UIPasteboard.general.string = lines.joined(separator: "\n")
        #endif
    }
}

struct DebugLogView: View {
    let logs: [String]
    
    var body: some View {
        VStack(alignment: .leading, spacing: 12) {
            Text("Arduino Debug Log")
                .font(.title2.bold())
            if logs.isEmpty {
                Text("No log messages received yet.")
                    .foregroundColor(.secondary)
            } else {
                ScrollView {
                    VStack(alignment: .leading, spacing: 6) {
                        ForEach(logs.indices, id: \.self) { idx in
                            Text(logs[idx])
                                .font(.system(.body, design: .monospaced))
                                .frame(maxWidth: .infinity, alignment: .leading)
                        }
                    }
                }
                Button {
                    copyLogs()
                } label: {
                    Label("Copy Output", systemImage: "doc.on.doc")
                }
                .buttonStyle(.borderedProminent)
            }
            Spacer()
        }
        .padding()
    }
    
    private func copyLogs() {
        #if canImport(UIKit)
        UIPasteboard.general.string = logs.joined(separator: "\n")
        #endif
    }
}

struct LatencyLogView: View {
    let latencies: [LatencySample]
    
    var body: some View {
        VStack(alignment: .leading, spacing: 12) {
            Text("Latency Log")
                .font(.title2.bold())
            if latencies.isEmpty {
                Text("Latency not received")
                    .foregroundColor(.secondary)
            } else {
                List(latencies.reversed()) { item in
                    HStack {
                        Text(String(format: "%.1f ms", item.latencyMs))
                        Spacer()
                        Text(item.sentAt, style: .time)
                            .foregroundColor(.secondary)
                    }
                }
            }
            Spacer()
        }
        .padding()
    }
}

private extension View {
    func glassCard() -> some View {
        self
            .padding()
            .background(.ultraThinMaterial)
            .clipShape(RoundedRectangle(cornerRadius: 24, style: .continuous))
            .overlay(
                RoundedRectangle(cornerRadius: 24, style: .continuous)
                    .stroke(Color.white.opacity(0.12), lineWidth: 1)
            )
    }
}

// MARK: - BLE Manager

final class BLEManager: NSObject, ObservableObject {
    @Published var isConnected = false
    @Published var isConnecting = false
    @Published var isTransmitting = false
    @Published var statusText = "Tap Connect to pair over BLE."
    
    // Publishes latency samples when peripheral echoes a timestamp.
    let latencyPublisher = PassthroughSubject<LatencySample, Never>()
    // Publishes touch bytes (9-byte payload: 0xCC + 8 rows) when touch_ic_test.ino is running.
    let touchPublisher = PassthroughSubject<[UInt8], Never>()
    // Publishes register dump (0xDD + 16 bytes)
    let debugPublisher = PassthroughSubject<[UInt8], Never>()
    // Publishes log lines (0xEE + utf8)
    let logPublisher = PassthroughSubject<String, Never>()
    
    private var central: CBCentralManager!
    private var peripheral: CBPeripheral?
    private var writeCharacteristic: CBCharacteristic?
    private var notifyCharacteristic: CBCharacteristic?
    
    // Nordic UART Service UUIDs to match ESP32 sketch and apps like nRF Connect / Bluefruit
    private let targetServiceUUID = CBUUID(string: "6E400001-B5A3-F393-E0A9-E50E24DCCA9E")
    private let rxCharacteristicUUID = CBUUID(string: "6E400002-B5A3-F393-E0A9-E50E24DCCA9E") // write to peripheral
    private let txCharacteristicUUID = CBUUID(string: "6E400003-B5A3-F393-E0A9-E50E24DCCA9E") // notify from peripheral
    private let targetNameSubstring = "ESP32C6-BLE-UI"
    
    override init() {
        super.init()
        central = CBCentralManager(
            delegate: self,
            queue: .main,
            options: [CBCentralManagerOptionShowPowerAlertKey: true]
        )
    }
    
    func toggleConnection() {
        if isConnected {
            disconnect()
        } else {
            connect()
        }
    }
    
    func refreshTransmitState() {
        isTransmitting = isConnected
    }
    
    func send(bits: UInt64) {
        guard isConnected,
              let peripheral,
              let writeCharacteristic,
              writeCharacteristic.properties.contains(.writeWithoutResponse) || writeCharacteristic.properties.contains(.write) else {
            return
        }
        
        var value = bits
        var timestamp = UInt64(Date().timeIntervalSince1970 * 1000)
        var buffer = Data()
        withUnsafeBytes(of: &value) { buffer.append(contentsOf: $0) }
        withUnsafeBytes(of: &timestamp) { buffer.append(contentsOf: $0) }
        
        peripheral.writeValue(buffer, for: writeCharacteristic, type: writeCharacteristic.properties.contains(.writeWithoutResponse) ? .withoutResponse : .withResponse)
        isTransmitting = true
    }
    
    // MARK: - Private
    
    private func connect() {
        let auth = CBCentralManager.authorization
        if auth == .denied || auth == .restricted {
            statusText = "Bluetooth permission denied. Enable in Settings."
            return
        }
        
        guard central.state == .poweredOn else {
            statusText = "Bluetooth is off. Enable Bluetooth to connect."
            return
        }
        statusText = "Scanning for ESP32…"
        isConnecting = true
        central.scanForPeripherals(withServices: [targetServiceUUID],
                                   options: [CBCentralManagerScanOptionAllowDuplicatesKey: false])
    }
    
    private func disconnect() {
        if let peripheral {
            central.cancelPeripheralConnection(peripheral)
        }
        isConnected = false
        isConnecting = false
        isTransmitting = false
        statusText = "Disconnected."
    }
}

// MARK: - CBCentralManagerDelegate

extension BLEManager: CBCentralManagerDelegate {
    func centralManagerDidUpdateState(_ central: CBCentralManager) {
        switch central.state {
        case .poweredOn:
            statusText = isConnected ? "Ready to send data." : "Bluetooth on. Tap Connect."
        case .poweredOff:
            statusText = "Bluetooth is off."
            disconnect()
        case .unauthorized:
            statusText = "Bluetooth permission denied. Allow access in Settings."
        case .unsupported:
            statusText = "BLE unsupported on this device."
        case .resetting:
            statusText = "Bluetooth resetting…"
        case .unknown:
            statusText = "Bluetooth state unknown."
        @unknown default:
            statusText = "Bluetooth state error."
        }
    }
    
    func centralManager(_ central: CBCentralManager,
                        didDiscover peripheral: CBPeripheral,
                        advertisementData: [String : Any],
                        rssi RSSI: NSNumber) {
        let name = peripheral.name ?? ""
        let matchesName = name.localizedCaseInsensitiveContains(targetNameSubstring)
        let hasService = (advertisementData[CBAdvertisementDataServiceUUIDsKey] as? [CBUUID])?
            .contains(targetServiceUUID) ?? false
        
        guard matchesName || hasService else { return }
        
        statusText = "Found \(name.isEmpty ? "ESP32" : name). Connecting…"
        self.peripheral = peripheral
        self.peripheral?.delegate = self
        central.stopScan()
        central.connect(peripheral, options: nil)
    }
    
    func centralManager(_ central: CBCentralManager,
                        didFailToConnect peripheral: CBPeripheral,
                        error: Error?) {
        statusText = "Failed to connect. \(error?.localizedDescription ?? "")"
        isConnecting = false
        isConnected = false
        isTransmitting = false
    }
    
    func centralManager(_ central: CBCentralManager,
                        didDisconnectPeripheral peripheral: CBPeripheral,
                        error: Error?) {
        statusText = "Disconnected."
        isConnecting = false
        isConnected = false
        isTransmitting = false
        writeCharacteristic = nil
    }
    
    func centralManager(_ central: CBCentralManager,
                        didConnect peripheral: CBPeripheral) {
        statusText = "Discovering services…"
        isConnected = true
        isConnecting = false
        isTransmitting = true // continuous transmit indicator while connected
        peripheral.discoverServices([targetServiceUUID])
    }
}

// MARK: - CBPeripheralDelegate

extension BLEManager: CBPeripheralDelegate {
    func peripheral(_ peripheral: CBPeripheral, didDiscoverServices error: Error?) {
        if let error {
            statusText = "Service discovery failed: \(error.localizedDescription)"
            return
        }
        guard let services = peripheral.services else { return }
        for service in services where service.uuid == targetServiceUUID {
            statusText = "Discovering characteristics…"
            peripheral.discoverCharacteristics([rxCharacteristicUUID, txCharacteristicUUID], for: service)
        }
    }
    
    func peripheral(_ peripheral: CBPeripheral,
                    didDiscoverCharacteristicsFor service: CBService,
                    error: Error?) {
        if let error {
            statusText = "Characteristic discovery failed: \(error.localizedDescription)"
            return
        }
        guard let chars = service.characteristics else { return }
        for char in chars {
            if char.uuid == rxCharacteristicUUID {
                writeCharacteristic = char
            }
            if char.uuid == txCharacteristicUUID {
                notifyCharacteristic = char
                peripheral.setNotifyValue(true, for: char)
            }
        }
        if writeCharacteristic != nil {
            statusText = "Connected and ready."
            isTransmitting = true
        }
    }
    
    func peripheral(_ peripheral: CBPeripheral,
                    didUpdateValueFor characteristic: CBCharacteristic,
                    error: Error?) {
        if let error {
            statusText = "Notify error: \(error.localizedDescription)"
            return
        }
        guard characteristic.uuid == txCharacteristicUUID,
              let data = characteristic.value,
              data.count >= 8 else { return }
        
        // Touch payload: leading 0xCC + 8 bytes of rows
        if data.count == 9, data.first == 0xCC {
            let bytes = Array(data.dropFirst().prefix(8))
            touchPublisher.send(bytes)
            return
        }
        
        // Register dump: 0xDD + 16 bytes
        if data.count == 17, data.first == 0xDD {
            let regs = Array(data.dropFirst().prefix(16))
            debugPublisher.send(regs)
            return
        }
        
        // Log message: 0xEE + utf8
        if data.count >= 2, data.first == 0xEE {
            if let text = String(data: data.dropFirst(), encoding: .utf8) {
                logPublisher.send(text)
            }
            return
        }
        
        // Latency payload: 8-byte timestamp
        if data.count == 8 {
            let sentStamp = data.withUnsafeBytes { $0.load(as: UInt64.self) }
            let sentDate = Date(timeIntervalSince1970: TimeInterval(sentStamp) / 1000.0)
            let now = Date()
            latencyPublisher.send(LatencySample(sentAt: sentDate, receivedAt: now))
        }
    }
}
