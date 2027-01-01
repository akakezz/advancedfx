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
    library_overlay = (root / "AfxHookSource/CameraOverlayDemoLibrary.cpp").read_text(encoding="utf-8")
    library_context = (root / "AfxHookSource/CameraOverlayDemoLibraryContext.h").read_text(encoding="utf-8")
    check("bool NetworkDiagnosticsOpen = false;" in library_context and
          'const bool networkDiagnosticsOpen = DrawDemoLibraryAccentHeader(' in library_overlay and
          'DrawDemoLibraryHint("Summarizes network-state reconstruction' in library_overlay,
          "Network reconstruction diagnostics start collapsed and expose contextual hover help")
    static_prop_start = overlay.index('ImGui::Checkbox("Disable static prop fading"')
    static_prop_end = overlay.index("if (g_NoStaticPropFade", static_prop_start)
    static_prop_section = overlay[static_prop_start:static_prop_end]
    check('TextSecondary("Prevents static props from fading during demo playback.")' in static_prop_section and
          'DrawOverlayHint("Overrides Source\'s native static-prop opacity fading' in static_prop_section,
          "The static prop fading fix explains its demo-only behavior and provides hover help")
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
    overlay_code = "\\n".join(line.split("//", 1)[0] for line in overlay.splitlines())
    check("dockedWindow->TabId == selection.TabId" in overlay_code and
          "FindWindowByID(selection.TabId)" not in overlay_code,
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
    style = braced_region(overlay, "static void ApplyOverlayVisualStyle()", "overlay appearance style")
    check("ImGuiCol_TabActive" in style and "ImGuiCol_ButtonHovered" in style and
          "ImGuiCol_TableHeaderBg" in style,
          "The shared overlay style covers tabs, controls and information tables")
    check("g_OverlayAppearance.SectionBackgrounds" in style and
          "g_OverlayAppearance.Contrast" in style and
          "g_OverlayAppearance.Spacing" in style,
          "The shared style responds to the three non-color appearance options")
    draw = braced_region(overlay, "void Draw()", "overlay draw")
    check(draw.index("ApplyOverlayFontScale();") < draw.index("ApplyOverlayVisualStyle();"),
          "Appearance styling is applied after the base style is reset and scaled")

    gui = (root / "AfxHookSource/Gui.cpp").read_text(encoding="utf-8")
    fitted_preview = braced_region(gui, "bool TryPresentFittedPreview(", "fitted preview presentation")
    check("D3DTEXF_LINEAR" in fitted_preview and
          "const bool drawOverlay = m_Active && g_FontTexture" in fitted_preview and
          "if (ok && drawOverlay)" in fitted_preview and
          "m_ImGuiRernderCacheManager.Dx9_Render(preview)" in fitted_preview,
          "Fitted presentation downsamples the native image and draws the HLAE overlay only when visible")
    check("(!CameraOverlay::IsOpen() && !CameraOverlay::PreviewHudVisible())" not in fitted_preview and
          "if (flags)" in fitted_preview,
          "Fitted preview presentation does not fall back merely because the overlay is hidden")

    resolution_controller = (root / "AfxHookSource/RecordingResolution.inl").read_text(encoding="utf-8")
    apply_resolution = braced_region(resolution_controller, "bool Apply(Size size, bool fit)", "recording resolution apply")
    managed_guard = apply_resolution.index("if (Managed)")
    check("Custom recording resolution is already active" in apply_resolution[managed_guard:] and
          apply_resolution.index("return false;", managed_guard) < apply_resolution.index("Register(size)"),
          "The command handler rejects a second apply before registering or queueing another mode change")
    recording_resolution_panel = braced_region(
        overlay, 'if (RecordingPanelHeader("Recording resolution", 2, true))',
        "recording resolution panel")
    check("!state.Managed" in recording_resolution_panel and
          "const bool editable = state.Supported" in recording_resolution_panel and
          "restore the original resolution before applying another mode" in recording_resolution_panel,
          "Resolution controls and Apply are disabled while a custom resolution is managed, with guidance to refit or restore")
    settings = braced_region(overlay, "static void DrawSettingsWindow()", "overlay settings window")
    check('ImGui::ColorEdit3("Accent color"' in settings and
          'ImGui::Checkbox("Section backgrounds"' in settings and
          'ImGui::Combo("Contrast"' in settings and
          'ImGui::Combo("Spacing"' in settings,
          "Appearance options are exposed in the existing Settings window")
    check(overlay.count("AppearanceAccentColor") >= 2 and
          overlay.count("AppearanceSectionBackgrounds") >= 2 and
          overlay.count("AppearanceContrast") >= 2 and
          overlay.count("AppearanceSpacing") >= 2,
          "All appearance options are read from and written to the existing ImGui settings file")
    check("ImVec4(0.62f, 0.65f, 0.69f, 1.0f)" in overlay,
          "The default and reset accent are neutral slate grey")

    check("resourceAdjustmentCountLabel" in overlay and "resourceCommandCountLabel" in overlay,
          "Resources counts sequence adjustments and command markers")
    check("void TextSecondary(const char *format, ...)" in overlay and
          "ImGui::TextDisabledV(format, args)" in overlay and
          "g_FontHelper" not in overlay and "helperFontConfig.SizePixels" not in overlay,
          "Helper text keeps the active font size instead of using a blurry tiny bitmap font")
    check('BeginMainTabBar("##hlae_tabs")' in overlay and
          "EndMainTabBar();" in overlay and "BeginMainTabBar(const char *id)" in overlay,
          "Primary workspaces use their own raised tab treatment")
    main_tabs = braced_region(overlay, "bool BeginMainTabBar(const char *id)", "main tab style")
    sub_tabs = braced_region(overlay, "bool BeginSubTabBar(const char *id)", "subtab style")
    check("ImGuiStyleVar_TabRounding" in main_tabs and
          "4.0f * g_UiScale" in main_tabs and
          "style.FramePadding.y + 2.5f * g_UiScale" in main_tabs,
          "Main tabs are larger, filled and more rounded")
    check("ImGuiStyleVar_TabRounding" in sub_tabs and
          "0.0f" in sub_tabs and "style.FramePadding.y * 0.42f" in sub_tabs,
          "Nested tabs are flatter, square-edged and visually subordinate")
    subtab_end = braced_region(overlay, "void EndSubTabBar()", "subtab end helper")
    check("ImGui::EndTabBar();" in subtab_end and "EndSubTabBar();" not in subtab_end,
          "The nested-tab helper closes ImGui's tab bar without recursion")
    editor = braced_region(overlay, 'if (ImGui::BeginTabItem("Editor"', "editor workspace")
    check('InputTextWithHint("##resource_project_search", "Search project..."' in editor and
          '"Project assets ("' in editor and '"Sequence items ("' in editor and
          "ImGui::Selectable(label.c_str(), g_OverlayPaths.editorWorkspaceTab == page" in editor and
          'ImGui::ArrowButton("##resource_category_toggle"' in editor and
          "resourceCategoryOpen[page]" in editor and "setEditorPage(page);" in editor and
          "resourceCategoryOpen[page] = true" not in editor,
          "Resources is a searchable browser with selectable manager rows and independent disclosure arrows")
    for category in ("pathsLabel", "camerasLabel", "effectsLabel", "clipsLabel",
                     "adjustmentsLabel", "commandsLabel"):
        check(f"browserCategory({category}," in editor,
              f"Resources browser exposes the {category} category")
    check("DrawCameraClipsPanel();" in editor and
          "DrawSequenceModifierPanel(mapping, demo, interval, false);" in editor and
          "DrawCommandMarkersPanel(int(g_SequencerFrame));" in editor,
          "Resource categories open their dedicated editing pages")
    check("static void DrawSequencerDetails(int playhead)" not in overlay and
          "g_FocusSequenceModifierResources = true" in overlay and
          "g_FocusCommandMarkersResources = true" in overlay,
          "Timeline-selected adjustments and commands route to the Resources browser")
    check('ImGui::BeginPopupContextItem("resource_camera_context")' in editor and
          'ImGui::BeginPopupContextItem("resource_effect_context")' in editor and
          'ImGui::BeginPopupContextItem("resource_clip_context")' in editor,
          "The project browser exposes object-specific context actions")
    cameras = braced_region(overlay, "static void DrawCamerasTab()", "camera resource manager")
    check("cameraListWidth" in cameras and "cameraRowWidth" in cameras and
          "ImVec2(cameraRowWidth, 0)" in cameras and
          "cameraListAvailable.y - footerHeight" in cameras and
          "minimumListHeight" not in cameras,
          "Camera list rows use full-width hit targets and stay within the space above the footer")
    demo_library = braced_region(overlay, 'if (ImGui::BeginTabItem("Demo Library"))', "Demo Library workspace")
    check("DrawDemoLibraryTab(MakeDemoLibraryOverlayContext());" in demo_library and
          "DrawCurrentDemoEventsPanel" not in demo_library,
          "The primary Demo Library workspace opens the multi-demo library directly")
    bookmark_builder = braced_region(
        library_overlay, "static DemoBookmarkScanResult BuildDemoBookmarkList(",
        "native bookmark list builder")
    bookmark_worker = braced_region(
        library_overlay, "static void StartDemoBookmarkListRefresh(",
        "native bookmark scan worker")
    bookmark_storage = (root / "shared/DemoBookmarks.cpp").read_text(encoding="utf-8")
    bookmark_listing = braced_region(
        bookmark_storage, "bool ListFolderBookmarks(",
        "folder bookmark reconciliation")
    bookmark_recovery = braced_region(
        bookmark_storage, "bool ListFolderJsonOnlyBookmarks(",
        "explicit JSON-only bookmark recovery")
    check("THREAD_MODE_BACKGROUND_BEGIN" in bookmark_worker and
          "THREAD_MODE_BACKGROUND_END" in bookmark_worker,
          "Bookmark scans use Windows background scheduling and restore the worker priority")
    check("ReadTextFile(demoFolder / L\"_events.txt\"" in bookmark_listing and
          "ReadJson(" not in bookmark_listing and
          "directory_iterator" not in bookmark_listing,
          "Normal bookmark listing reads only the folder-wide master file")
    check("directory_iterator" in bookmark_recovery and
          "ReadJson(" in bookmark_recovery and "usedJson" in bookmark_recovery,
          "The explicit recovery path alone scans per-demo JSON for orphan bookmarks")
    check("DemoBookmarkListEntryLess" in bookmark_builder and
          "ListFolderJsonOnlyBookmarks" in bookmark_builder and
          "if (includeJsonOnly)" in bookmark_builder,
          "The browser preserves master-line ordering and only scans JSON on explicit recovery")
    check("DemoBookmarkListEntryLess" in library_overlay and
          "MasterLineIndex < b.MasterLineIndex" in library_overlay and
          "RecordedAt <" not in bookmark_builder,
          "Bookmark results group source folders and preserve exact master-file line order")
    bookmark_tab = braced_region(library_overlay, 'if (ImGui::BeginTabItem("Bookmarks"))',
                                 "Demo Library bookmarks tab")
    check('ImGui::Button("Refresh bookmarks")' in bookmark_tab and
          'ImGui::Button("Find JSON-only bookmarks")' in bookmark_tab,
          "The overlay exposes normal refresh separately from JSON-only recovery")
    check("!roots.empty()" in bookmark_tab and
          "ui.BookmarkListLoaded" in bookmark_tab and
          "!ui.BookmarkListDirty" in bookmark_tab and
          "!ui.BookmarkWorker.valid()" in bookmark_tab and
          "!ui.BookmarkRetryBlocked" in bookmark_tab and
          "query.empty() && visibleBookmarks.empty()" in bookmark_tab and
          '"No bookmarks found."' in bookmark_tab and
          'Bookmarks are listed from _events.txt.' in bookmark_tab and
          'Per-demo .json files are needed to load and edit bookmark details' in bookmark_tab,
          "Bookmark storage guidance appears only for an empty, fully loaded unfiltered list")
    check("RequestDemoBookmarkListRefresh(ui);" not in bookmark_tab[
              bookmark_tab.index('if (ImGui::BeginCombo("Bookmark source folder"'):
              bookmark_tab.index('if (ImGui::Button("Refresh bookmarks"))')],
          "Changing the source-folder filter reuses cached bookmark results")
    check("UpdateDemoBookmarkResultsAfterSave(editor)" in library_overlay and
          "ui.BookmarkListDirty = true;" not in braced_region(
              library_overlay, "static bool SaveDemoBookmarkEditor(", "bookmark editor save"),
          "Saving one demo updates its cached rows instead of rescanning every source folder")
    inspector = braced_region(overlay, "static void DrawEditorInspectorWindow()", "Inspector window")
    check('beginContextTab("Events", 6)' in inspector and
          "DrawCurrentDemoEventsPanel(currentDemoPlayhead);" in inspector and
          "GetSequencerTimeline().FocusEvents" in inspector,
          "Current-demo event browsing is an Inspector context and timeline markers focus it")
    menuStart = overlay.index('if (ImGui::BeginMenu("Project"))')
    menuEnd = overlay.index('ImGui::EndMenu();', menuStart)
    menuCode = overlay[menuStart:menuEnd]
    openAction = menuCode[menuCode.index('ImGui::MenuItem("Open camera project...")'):
                          menuCode.index('ImGui::MenuItem("Save camera project...")')]
    saveAction = menuCode[menuCode.index('ImGui::MenuItem("Save camera project...")'):
                          menuCode.index('ImGui::Separator();')]
    check("g_ShowProjectWindow" not in openAction and "g_ShowProjectWindow" not in saveAction,
          "Opening or saving a project from the menu does not open the Project tools window")
    clearRequest = overlay.index("g_RequestClearProjectContentsPopup = true;")
    rootOpen = overlay.index("if (g_RequestClearProjectContentsPopup)", menuStart)
    endMenuBar = overlay.index("ImGui::EndMenuBar();", menuStart)
    check(clearRequest < endMenuBar < rootOpen and
          'ImGui::OpenPopup("Clear project contents");' in overlay[rootOpen:rootOpen + 320],
          "Clear Project requests are deferred until the Studio root popup scope")
    clear = braced_region(overlay, "static void DrawClearProjectContentsPopup()", "project clear dialog")
    for label in ("Campaths (", "Cameras (", "Effects and their assignments (", "Camera clips (",
                  "Sequence adjustments (", "Command markers (not undoable, "):
        check(f'ImGui::Checkbox(("{label}' in clear,
              f"Project clear dialog exposes item counts for {label}")
    check("previewClipCount" in clear and "previewTotal" in clear and
          "previewAdjustmentCount" in clear and "previewEffectAssignmentCount" in clear,
          "Bulk reset previews the number of direct and dependent items removed")
    check("MirvCam_ClearProjectContent(" in clear and "paths.BeginEdit();" in clear and
          "paths.FinishEdit();" in clear and "g_CommandSystem.ClearTickMarkers();" in clear,
          "Bulk reset uses grouped camera/path history and explicitly handles optional command markers")
    check("g_ShowProjectImportNotification" in overlay and "g_ProjectImportSummary" in overlay and
          '"Project imported successfully"' in overlay and 'ImGui::SmallButton("Open Project Tools")' in overlay,
          "Project imports show a dismissible item summary with an explicit Project Tools action")
    check("Undo restores campaths and camera-side content in their respective history steps" in clear,
          "Bulk reset explains the separate existing undo histories")
    check('ImGui::BeginPopupContextItem("path_context")' in overlay and
          'ImGui::BeginPopupContextItem("camera_context")' in overlay and
          'ImGui::BeginPopupContextItem("effect_context")' in overlay and
          'ImGui::BeginPopupContextItem("camera_clip_context")' in overlay,
          "Project resources expose appropriate context actions")
    check("MirvCam_ProjectDirty()" in overlay and
          '"Unsaved changes" : "Saved"' in overlay,
          "The Studio toolbar exposes the actual project saved/dirty state")
    check('ImGui::SmallButton("Resources")' in overlay and
          "g_FocusResourcesEditor = true" in overlay and
          'ImGui::SetWindowFocus("HLAE Studio")' in overlay,
          "Sequencer can focus Studio's Resources browser without changing its selected category")
    check('ImGui::SmallButton("Zoom -")' in overlay and
          'ImGui::SmallButton("Zoom +")' in overlay and
          'ImGui::Checkbox("Snap", &timebase.Snap)' in overlay and
          'ImGui::SmallButton("Ruler")' in overlay and
          'ImGui::BeginPopup("sequencer_timebase")' in overlay and
          'ImGui::BeginNeoGroup("Sequence", &g_SequencerSequenceOpen)' in overlay and
          'DrawSequencerExtraTracks(visibleStart, visibleEnd);' in overlay,
          "Sequencer toolbar consolidates zoom, snapping and ruler settings; clips, adjustments and commands share a group")
    neo_internal = (root / "shared/overlay/third_party/imgui_neo_sequencer/imgui_neo_internal.cpp").read_text(encoding="utf-8")
    neo_sequencer = (root / "shared/overlay/third_party/imgui_neo_sequencer/imgui_neo_sequencer.cpp").read_text(encoding="utf-8")
    command_track = (root / "AfxHookSource/CameraOverlayCommandMarkerTrack.cpp").read_text(encoding="utf-8")
    check("IM_COL32(218, 228, 242, 210)" in neo_internal and
          "IM_COL32(125, 143, 166, 92)" in neo_internal and
          "ruler.Mode != 0" in neo_sequencer and "TimelineRulerMarks(ruler" in neo_sequencer and
          "primaryFrames" in neo_sequencer and "blockHovered" in neo_sequencer and
          "blockHovered ?" in neo_sequencer,
          "Major/minor grid lines span all ruler modes and clip hover/selection outlines are distinct")
    check("IM_COL32(65, 126, 166, 230)" in overlay and
          "IM_COL32(150, 105, 198, 210)" in overlay and
          "IM_COL32(226, 170, 94, 255)" in command_track,
          "Camera clips, adjustments and command markers use distinct category tints")
    check("io.KeyAlt" in neo_sequencer and "SetScrollY(" in neo_sequencer and
          "io.KeyShift || io.MouseWheelH" in neo_sequencer,
          "Alt+wheel scrolls timeline rows while Shift+wheel retains horizontal time scrolling")
    check("SpanSelection" in neo_sequencer and "selectionId" in neo_sequencer and
          "NeoIsTimelineSpanSelected(spanSelectionId)" in overlay,
          "Timeline span blocks support click and box multi-selection")
    check("interactiveSelectionId = editFades && (inHovered || outHovered) ? 0 : spanSelectionId" in overlay and
          "editingFadeHandle" in overlay,
          "Ctrl-dragging a fade handle edits the fade without toggling its block selection")
    check("NeoIsKeyframeSelected(&s_cache.ticks[i])" in overlay and
          "s_selectionAnchorPath" in overlay and
          "GetIO().KeyShift && !ImGui::GetIO().KeyCtrl" in overlay,
          "Campath keyframes support exclusive click, anchored Shift ranges and Ctrl toggles")

    project = (root / "AfxHookSource/CinematicProject.inl").read_text(encoding="utf-8")
    mirv = (root / "AfxHookSource/MirvCam.cpp").read_text(encoding="utf-8")
    check("bool MirvCam_ProjectDirty()" in project and
          "g_CommandSystem.GetTickMarkerRevision()" in project and
          "CinematicSessionEditIndex() != g_CameraProjectSavedEditIndex" in project and
          "m_CamPaths.IsDirty()" in project,
          "Project dirty state accounts for camera state, command markers and path collection")
    check("MarkCameraProjectSavepoint();" in project and
          "bool MirvCam_ClearProjectContent(" in mirv and
          "CameraEditTransaction history;" in mirv,
          "Project save/load establishes savepoints and bulk camera clearing is one history transaction")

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
