from pathlib import Path

from overlay_source_extract import (
    braced_region,
    marker_at,
    marker_before,
    source_region,
)


def check(condition, message):
    if not condition:
        raise AssertionError(message)


def expect_error(callback, text):
    try:
        callback()
    except RuntimeError as error:
        check(text in str(error), f"Expected error containing {text!r}, got {error!r}")
    else:
        raise AssertionError(f"Expected RuntimeError containing {text!r}")


def main():
    root = Path(__file__).resolve().parents[3]
    overlay = (root / "AfxHookSource/CameraOverlay.cpp").read_text(encoding="utf-8")
    check("editor->SelectedTabId = ImHashStr(\"HLAE Studio\")" in overlay,
          "Fresh dock layouts explicitly select HLAE Studio rather than relying on tab insertion order")
    check("g_StudioDockTabMigrationPending" in overlay and "node->SelectedTabId == graph->ID" in overlay,
          "Existing layouts migrate only the old default Graph selection when Studio and Graph share a dock node")
    check("ImGuiDockNodeFlags_KeepAliveOnly" in overlay,
          "The dockspace remains alive while the overlay is closed")
    capture_at = overlay.index("if (!keepAliveOnly && g_OverlayDockTabCaptureRequested)")
    dockspace_at = overlay.index("ImGui::DockSpace(dockspaceId", capture_at)
    check("node->SelectedTabId = selectedTab" in overlay[capture_at:dockspace_at],
          "The user's selected tab is seeded before DockSpace can rebuild its tab bar")
    check("node->TabBar->SelectedTabId = selection.TabId" in overlay and
          "node->TabBar->NextSelectedTabId = 0" in overlay and
          "node->TabBar->NextSelectedTabId = selection.TabId" not in overlay,
          "Tab restoration must not enqueue the selected tab as a focus request")
    check("ImGui::FocusWindow(nullptr)" in overlay,
          "Incidental focus from the tab-bar rebuild is cleared without changing selection")
    check("ImGui::SaveIniSettingsToDisk(io.IniFilename)" in overlay,
          "Closing the overlay immediately persists the dock selection")
    sample = "prefix START body END suffix"
    check(marker_at(sample, "START", "test marker") == 7, "Marker lookup returns the exact offset")
    check(source_region(sample, "START", "END", "test region") == "START body ",
          "Named source regions include their start marker and exclude the end marker")
    check(marker_before(sample, "prefix", "test predecessor", sample.index("START")) == 0,
          "Preceding marker lookup finds the nearest prior occurrence")

    cpp = r'''void Target() {
    const char *closeBrace = "}";
    const char *escapedQuote = "this is still a string: \" }";
    const char braceCharacter = '{';
    // This unmatched open brace belongs to a line comment: {
    /* This unmatched close brace belongs to a block comment: } */
    const char *raw = R"tag( { } )tag";
    if (true) {
        const char *nested = "}";
    }
}
AFTER_TARGET
'''
    extracted = braced_region(cpp, "void Target()", "target fixture")
    check(extracted.startswith("void Target() {"), "Brace extraction starts at the function signature")
    check(extracted.endswith("}"), "Brace extraction ends at the matching function close")
    check("AFTER_TARGET" not in extracted, "Brace extraction stops before the following declaration")
    check("R\"tag(" in extracted, "Raw strings are retained inside the extracted region")

    expect_error(lambda: marker_at("abc", "missing", "missing test marker"), "missing test marker")
    expect_error(lambda: source_region("start only", "start", "missing", "missing end"), "missing end")
    expect_error(lambda: braced_region("void Broken() {", "void Broken()", "unterminated fixture"),
                 "unterminated production function")
    print("Overlay source extraction tests passed.")


if __name__ == "__main__":
    main()
