// GTAVSWITCH360 Converter (2026-12-16): a window around tools/converter/convert.sh. Choose your Xbox 360 GTA V files,
// Lossless.dll and prod.keys, and where the SD-card folder goes; it runs the converter and shows its steps and log.
// Built by tools/converter/app/build_launcher.sh (swiftc, no Xcode project).
import AppKit
import SwiftUI

@main
struct ConverterApp: App {
    var body: some Scene {
        WindowGroup("GTAVSWITCH360 Converter") {
            ContentView().frame(minWidth: 720, minHeight: 620)
        }
        .windowResizability(.contentMinSize)
    }
}

/// A development build runs the checkout it was built from (build_launcher.sh writes repo_path.txt into it). The
/// release app has no such file: its bootstrap.sh downloads the source to Application Support and runs it from there.
func developmentRoot() -> String? {
    guard let url = Bundle.main.url(forResource: "repo_path", withExtension: "txt"),
          let text = try? String(contentsOf: url, encoding: .utf8) else { return nil }
    let path = text.trimmingCharacters(in: .whitespacesAndNewlines)
    return FileManager.default.fileExists(atPath: path + "/tools/converter/convert.sh") ? path : nil
}

/// Where the release app keeps the source, its tools and its build caches (40 GB or so after the first build).
func releaseSourceFolder() -> String {
    let base = FileManager.default.urls(for: .applicationSupportDirectory, in: .userDomainMask).first!
    return base.appendingPathComponent("GTAVSWITCH360/source").path
}

final class Converter: ObservableObject {
    @Published var log = ""
    @Published var step = 0
    @Published var total = 12
    @Published var stepTitle = ""
    @Published var running = false
    @Published var result: String?
    @Published var failure: String?
    private var process: Process?

    func start(xbox: String, lossless: String, keys: String, out: String, jobs: Int) {
        log = ""; step = 0; stepTitle = ""; result = nil; failure = nil
        var args = ["--xbox", xbox, "--out", out, "--jobs", String(jobs)]
        if !lossless.isEmpty { args += ["--lossless", lossless] }
        if !keys.isEmpty { args += ["--keys", keys] }

        let p = Process()
        // caffeinate: the Mac stays awake for the hour or two of the first build.
        p.executableURL = URL(fileURLWithPath: "/usr/bin/caffeinate")
        if let root = developmentRoot() {
            p.arguments = ["-i", "/bin/bash", root + "/tools/converter/convert.sh"] + args
            p.currentDirectoryURL = URL(fileURLWithPath: root)
        } else if let bootstrap = Bundle.main.path(forResource: "bootstrap", ofType: "sh") {
            p.arguments = ["-i", "/bin/bash", bootstrap, releaseSourceFolder()] + args
            p.currentDirectoryURL = URL(fileURLWithPath: NSHomeDirectory())
        } else {
            failure = "This app is incomplete (no bootstrap.sh inside). Download it again."
            return
        }
        var env = ProcessInfo.processInfo.environment
        let home = NSHomeDirectory()
        env["PATH"] = "/opt/homebrew/bin:/usr/local/bin:\(home)/.orbstack/bin:/usr/bin:/bin:/usr/sbin:/sbin"
        p.environment = env
        let pipe = Pipe()
        p.standardOutput = pipe
        p.standardError = pipe
        pipe.fileHandleForReading.readabilityHandler = { [weak self] handle in
            let data = handle.availableData
            guard !data.isEmpty, let text = String(data: data, encoding: .utf8) else { return }
            DispatchQueue.main.async { self?.consume(text) }
        }
        p.terminationHandler = { [weak self] proc in
            DispatchQueue.main.async {
                pipe.fileHandleForReading.readabilityHandler = nil
                guard let self else { return }
                self.running = false
                if proc.terminationStatus != 0 && self.failure == nil && self.result == nil {
                    self.failure = proc.terminationReason == .uncaughtSignal
                        ? "Stopped." : "The converter stopped with code \(proc.terminationStatus). See the log."
                }
            }
        }
        do {
            try p.run()
            process = p
            running = true
        } catch {
            failure = "Could not start the converter: \(error.localizedDescription)"
        }
    }

    func stop() {
        guard let p = process, p.isRunning else { return }
        // Everything under it too: bash, ninja, docker and the compilers (deepest first).
        for pid in descendants(of: p.processIdentifier).reversed() { kill(pid, SIGTERM) }
        p.terminate()
    }

    private func descendants(of pid: Int32) -> [Int32] {
        let pgrep = Process()
        pgrep.executableURL = URL(fileURLWithPath: "/usr/bin/pgrep")
        pgrep.arguments = ["-P", String(pid)]
        let out = Pipe()
        pgrep.standardOutput = out
        guard (try? pgrep.run()) != nil else { return [] }
        pgrep.waitUntilExit()
        let text = String(data: out.fileHandleForReading.readDataToEndOfFile(), encoding: .utf8) ?? ""
        let children = text.split(separator: "\n").compactMap { Int32($0) }
        return children.flatMap { [$0] + descendants(of: $0) }
    }

    private func consume(_ text: String) {
        for line in text.split(separator: "\n", omittingEmptySubsequences: false) {
            let s = String(line)
            if s.hasPrefix("##STEP ") {
                let rest = s.dropFirst(7)
                let parts = rest.split(separator: " ", maxSplits: 1)
                let counts = parts.first?.split(separator: "/") ?? []
                if counts.count == 2, let n = Int(counts[0]), let t = Int(counts[1]) { step = n; total = t }
                stepTitle = parts.count > 1 ? String(parts[1]) : ""
                log += "\n▶ \(stepTitle)\n"
            } else if s.hasPrefix("##DONE ") {
                result = String(s.dropFirst(7))
            } else if s.hasPrefix("##FAIL ") {
                failure = String(s.dropFirst(7))
                log += "✖ \(failure ?? "")\n"
            } else if !s.isEmpty {
                log += s + "\n"
            }
        }
        if log.count > 200_000 { log = String(log.suffix(150_000)) }
    }
}

struct PathRow: View {
    let title: String
    let hint: String
    @Binding var path: String
    let folder: Bool
    let optional: Bool

    var body: some View {
        VStack(alignment: .leading, spacing: 4) {
            HStack {
                Text(title).font(.headline)
                if optional { Text("optional").font(.caption).foregroundStyle(.secondary) }
            }
            HStack {
                TextField(hint, text: $path)
                    .textFieldStyle(.roundedBorder)
                    .font(.system(.body, design: .monospaced))
                Button("Browse…") { browse() }
                if optional && !path.isEmpty { Button("Clear") { path = "" } }
            }
        }
    }

    private func browse() {
        let panel = NSOpenPanel()
        panel.canChooseDirectories = folder
        panel.canChooseFiles = !folder
        panel.canCreateDirectories = folder
        panel.allowsMultipleSelection = false
        panel.message = hint
        if panel.runModal() == .OK, let url = panel.url { path = url.path }
    }
}

struct ContentView: View {
    @StateObject private var converter = Converter()
    @AppStorage("xbox") private var xbox = ""
    @AppStorage("lossless") private var lossless = ""
    @AppStorage("keys") private var keys = ""
    @AppStorage("out") private var out = ""
    @AppStorage("jobs") private var jobs = 4

    var body: some View {
        VStack(alignment: .leading, spacing: 14) {
            VStack(alignment: .leading, spacing: 2) {
                Text("GTAVSWITCH360 Converter").font(.largeTitle).bold()
                Text("Your own Xbox 360 GTA V → a Switch SD card, with LSFG frame generation and a HOME menu icon.")
                    .foregroundStyle(.secondary)
            }
            PathRow(title: "Xbox 360 game files",
                    hint: "Folder with the Install disc .iso, the Play disc .iso and Title Update 27",
                    path: $xbox, folder: true, optional: false)
            PathRow(title: "Lossless.dll (frame generation)",
                    hint: "Lossless Scaling 3.2.2 or later: Steam/steamapps/common/Lossless Scaling/Lossless.dll",
                    path: $lossless, folder: false, optional: true)
            PathRow(title: "prod.keys (HOME menu icon)",
                    hint: "Your console's keys, dumped with Lockpick_RCM (switch/prod.keys on the SD card)",
                    path: $keys, folder: false, optional: true)
            PathRow(title: "Output folder or SD card",
                    hint: "Where the SD-card files go (the SD card itself works)",
                    path: $out, folder: true, optional: false)
            HStack {
                Stepper("Compiler jobs: \(jobs)", value: $jobs, in: 2...8)
                    .help("4 suits 16 GB of memory; more is faster with more memory")
                Spacer()
                if converter.running {
                    Button("Stop", role: .destructive) { converter.stop() }
                } else {
                    Button {
                        converter.start(xbox: xbox, lossless: lossless, keys: keys, out: out, jobs: jobs)
                    } label: {
                        Text("Convert").frame(minWidth: 120)
                    }
                    .keyboardShortcut(.defaultAction)
                    .disabled(xbox.isEmpty || out.isEmpty)
                }
            }
            if converter.running || converter.step > 0 {
                VStack(alignment: .leading, spacing: 4) {
                    ProgressView(value: Double(max(converter.step - (converter.result == nil ? 1 : 0), 0)),
                                 total: Double(converter.total))
                    Text(converter.result != nil ? "Done" :
                            "Step \(converter.step) of \(converter.total): \(converter.stepTitle)")
                        .font(.callout)
                }
            }
            if let done = converter.result {
                HStack {
                    Label("Ready: copy the folder's contents to your SD card (see the how-to-install file in it).",
                          systemImage: "checkmark.circle.fill").foregroundStyle(.green)
                    Spacer()
                    Button("Show in Finder") { NSWorkspace.shared.open(URL(fileURLWithPath: done)) }
                }
            }
            if let error = converter.failure {
                Label(error, systemImage: "xmark.octagon.fill").foregroundStyle(.red).textSelection(.enabled)
            }
            ScrollViewReader { proxy in
                ScrollView {
                    Text(converter.log.isEmpty ? "The first conversion takes 1-3 hours (most of it the shader cache and "
                         + "the Switch build); later ones reuse what is already built and take minutes." : converter.log)
                        .font(.system(.caption, design: .monospaced))
                        .frame(maxWidth: .infinity, alignment: .leading)
                        .textSelection(.enabled)
                        .padding(8)
                    Color.clear.frame(height: 1).id("end")
                }
                .background(Color(nsColor: .textBackgroundColor))
                .clipShape(RoundedRectangle(cornerRadius: 6))
                .onChange(of: converter.log) { proxy.scrollTo("end", anchor: .bottom) }
            }
            Text("Everything stays on this Mac. Never share the output: it holds files from your game, your DLL and your keys.")
                .font(.caption).foregroundStyle(.secondary)
        }
        .padding(20)
    }
}
