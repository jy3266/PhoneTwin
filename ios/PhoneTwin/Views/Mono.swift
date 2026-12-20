import SwiftUI

// Black-and-white app UI (0.4.4): black panels, white text and outlines, grey for secondary things.
// The scan's point colours are content and keep their colour; marks are told apart by shape and grey level.

/// Outlined black button; `filled` (the main action, a running walk test) = white with black text.
struct MonoButton: ButtonStyle {
    var filled = false
    @Environment(\.isEnabled) private var enabled
    func makeBody(configuration: Configuration) -> some View {
        configuration.label
            .font(.subheadline.weight(.semibold))
            .padding(.horizontal, 12).padding(.vertical, 7)
            .foregroundColor(filled ? .black : .white)
            .background(RoundedRectangle(cornerRadius: 6).fill(filled ? Color.white : Color.black))
            .overlay(RoundedRectangle(cornerRadius: 6).stroke(Color(white: filled ? 1 : 0.55), lineWidth: 1))
            .opacity(configuration.isPressed ? 0.6 : (enabled ? 1 : 0.4))
    }
}

/// Switches with a grey track (a white track would hide the white knob).
struct MonoSwitch: ToggleStyle {
    func makeBody(configuration: Configuration) -> some View {
        Toggle(configuration).toggleStyle(.switch).tint(Color(white: 0.5))
    }
}

enum Mono {
    static let dim = Color(white: 0.55)
    /// Emoji-capable symbols drawn as plain text (no colour emoji).
    static func text(_ s: String) -> String { s + "\u{FE0E}" }
}
