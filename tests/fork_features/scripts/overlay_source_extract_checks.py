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
    check('editor->SelectedTabId = ImHashStr("#TAB", 0, ImHashStr("HLAE Studio"))' in overlay,
          "Fresh dock layouts seed the HLAE Studio tab ID, not its distinct window ID")
    check("g_StudioDockTabMigrationPending" in overlay and "node->SelectedTabId == graph->TabId" in overlay,
          "Existing layouts migrate only the old default Graph tab when Studio and Graph share a dock node")
    check("node->SelectedTabId = studio->TabId" in overlay and
          "node->TabBar->SelectedTabId = node->TabBar->NextSelectedTabId = studio->TabId" in overlay,
          "Post-submit default and migration selection writes valid tab IDs")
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
    check("dockedWindow->TabId == selection.TabId" in overlay and
          "FindWindowByID(selection.TabId)" not in overlay,
          "Saved dock tab IDs are matched against ImGuiWindow::TabId, not the distinct window ID")
    check("node->TabBar->NextSelectedTabId" in overlay[capture_at:dockspace_at],
          "A tab selection still queued when closing takes precedence over the previous selected ID")
    for window_name in ("HLAE Studio", "Campath Graph", "HLAE Sequencer", "HLAE Inspector"):
        begin = f'ImGui::Begin("{window_name}"'
        begin_at = overlay.index(begin)
        begin_end = overlay.index("))", begin_at) if window_name == "HLAE Inspector" else overlay.index("))", begin_at)
        check("ImGuiWindowFlags_NoFocusOnAppearing" in overlay[begin_at:begin_end],
              f"{window_name} must not steal focus merely because the overlay was reopened")
    check("ImGui::SetNextWindowFocus()" in overlay and "ImGui::FocusWindow(studio)" in overlay,
          "Explicit Studio/Graph focus actions and first-layout focus remain supported")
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
