import SwiftUI

public struct KeyMappingsView: View {
    @ObservedObject var store: EngineStore
    @Environment(\.dismiss) private var dismiss
    @State private var filterText: String = ""
    @State private var filterMode: String = "All"

    private var filteredMappings: [KeyMappingEntry] {
        let counts = Dictionary(grouping: store.keyMappings, by: { $0.customShortcut }).mapValues(\.count)
        return store.keyMappings.filter { entry in
            let matchesMode: Bool = {
                switch filterMode {
                case "Customized": return entry.isCustomized
                case "Conflicts":  return (counts[entry.customShortcut] ?? 0) > 1
                default:           return true
                }
            }()
            let matchesText = filterText.isEmpty ||
                entry.command.localizedCaseInsensitiveContains(filterText) ||
                entry.menu.localizedCaseInsensitiveContains(filterText) ||
                entry.customShortcut.localizedCaseInsensitiveContains(filterText)
            return matchesMode && matchesText
        }
    }

    public var body: some View {
        VStack(spacing: 0) {
            HStack(spacing: 10) {
                PrezentPrismMark(size: 24)
                Text("Key Mappings")
                    .font(.system(size: 15, weight: .bold))
                Spacer()
                Picker("", selection: $filterMode) {
                    Text("All").tag("All")
                    Text("Customized").tag("Customized")
                    Text("Conflicts").tag("Conflicts")
                }
                .pickerStyle(.segmented)
                .frame(width: 240)
                BoothIconButton(systemImage: "arrow.counterclockwise", tooltip: "Reset All to ProPresenter Defaults") {
                    store.keyMappings = KeyMappingEntry.proPresenterDefaults
                }
                BoothIconButton(systemImage: "xmark", tooltip: "Close") { dismiss() }
            }
            .padding(12)
            .background(BrandTokens.BoothDark.surfaceCanvas.swiftUIColor)

            PrezentBrandAccentLine()

            HStack(spacing: 8) {
                Image(systemName: "magnifyingglass")
                    .foregroundColor(BrandTokens.BoothDark.textMuted.swiftUIColor)
                TextField("Filter commands or shortcuts (e.g. Clear, F1, Screens)…", text: $filterText)
                    .textFieldStyle(.roundedBorder)
            }
            .padding(10)
            .background(BrandTokens.BoothDark.surfacePanel.swiftUIColor)

            List {
                ForEach(filteredMappings) { entry in
                    HStack {
                        Text(entry.menu.uppercased())
                            .font(.system(size: 9.5, weight: .bold, design: .monospaced))
                            .foregroundColor(BrandTokens.BrandAccents.prismCyan.swiftUIColor)
                            .frame(width: 96, alignment: .leading)
                        Text(entry.command)
                            .font(.system(size: 12.5, weight: .medium))
                        Spacer()
                        Text(entry.customShortcut)
                            .font(.system(size: 11.5, weight: .bold, design: .monospaced))
                            .padding(.horizontal, 8)
                            .padding(.vertical, 3)
                            .background(BrandTokens.BoothDark.surfaceElevated.swiftUIColor)
                            .cornerRadius(5)
                            .overlay(
                                RoundedRectangle(cornerRadius: 5)
                                    .stroke(entry.isCustomized
                                            ? BrandTokens.BrandAccents.prismCoral.swiftUIColor
                                            : BrandTokens.BoothDark.borderSubtle.swiftUIColor, lineWidth: 1)
                            )
                    }
                    .padding(.vertical, 2)
                }
            }
            .listStyle(.plain)
            .scrollContentBackground(.hidden)
            .background(BrandTokens.BoothDark.surfaceCanvas.swiftUIColor)
        }
        .preferredColorScheme(.dark)
        .frame(width: 680, height: 500)
    }
}
