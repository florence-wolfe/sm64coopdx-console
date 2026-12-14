// ares_corner.swift PID SLOT: puts that Ares instance's game window in a corner of the main display, by its slot:
// 0 top left, 1 top right, 2 bottom left, 3 bottom right, 4 the middle (a fifth console's). Each window is made
// to fit a quarter of the display (its shape kept), within the menu bar and the Dock. Through the Accessibility
// API, by the instance's process ID: System Events (osascript) addresses a process by its name, so every Ares
// was the first one. It doesn't bring Ares to the front: keys typed meanwhile into another app went to the
// emulator (a reset). Needs Accessibility permission for the terminal running it.
// Usage: swift n64/tools/ares_corner.swift PID SLOT
import AppKit
import ApplicationServices

let args = CommandLine.arguments
guard args.count == 3, let pid = pid_t(args[1]), let slot = Int(args[2]), let screen = NSScreen.screens.first else {
    FileHandle.standardError.write("usage: ares_corner.swift PID SLOT\n".data(using: .utf8)!)
    exit(2)
}
// window positions are from the main display's top left; NSScreen's frames from its bottom left
let visible = screen.visibleFrame
let left = visible.minX, top = screen.frame.height - visible.maxY, width = visible.width, height = visible.height

func attribute<T>(_ element: AXUIElement, _ name: String) -> T? {
    var value: CFTypeRef?
    guard AXUIElementCopyAttributeValue(element, name as CFString, &value) == .success else { return nil }
    return value as? T
}

func size(of window: AXUIElement) -> CGSize? {
    guard let value: AXValue = attribute(window, kAXSizeAttribute) else { return nil }
    var size = CGSize.zero
    return AXValueGetValue(value, .cgSize, &size) ? size : nil
}

guard let windows: [AXUIElement] = attribute(AXUIElementCreateApplication(pid), kAXWindowsAttribute) else {
    FileHandle.standardError.write("ares_corner: no windows for \(pid) (Accessibility permission?)\n".data(using: .utf8)!)
    exit(1)
}
for window in windows {
    let title: String? = attribute(window, kAXTitleAttribute)
    guard let old = size(of: window), title?.isEmpty == false, old.height > 200 else { continue } // its hidden one
    let scale = min(width / 2 / old.width, height / 2 / old.height, 1)
    var wanted = CGSize(width: (old.width * scale).rounded(.down), height: (old.height * scale).rounded(.down))
    AXUIElementSetAttributeValue(window, kAXSizeAttribute as CFString, AXValueCreate(.cgSize, &wanted)!)
    let new = size(of: window) ?? wanted // what Ares took
    let x = slot == 1 || slot == 3 ? left + width - new.width : slot == 4 ? left + (width - new.width) / 2 : left
    let y = slot == 2 || slot == 3 ? top + height - new.height : slot == 4 ? top + (height - new.height) / 2 : top
    var origin = CGPoint(x: x.rounded(), y: y.rounded())
    AXUIElementSetAttributeValue(window, kAXPositionAttribute as CFString, AXValueCreate(.cgPoint, &origin)!)
}
