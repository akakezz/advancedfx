# Getting Started with HLAE TF2 Tools

Welcome to **HLAE TF2 Tools!**

This is a TF2-focused version of HLAE that adds tools for reviewing demos, finding interesting gameplay moments, creating cinematic camera shots, and recording footage.

You don't need to understand everything to get started. This guide will introduce the interface and help you find your first interesting moment in a demo.

## 1. Before you begin

You'll need:

- Windows 10 or newer.
- A working Steam installation of Team Fortress 2.
- HLAE TF2 Tools installed.
- At least one TF2 demo (\`.dem\`) to explore.

You can find the latest version on the [Releases page](https://github.com/akakezz/advancedfx/releases).

**A quick safety note:** Use HLAE for demo viewing and content creation. Do not join VAC-protected servers while using it.

## 2. Open HLAE Studio

Start HLAE and launch Team Fortress 2.

Once you're in the game, press **F8** to open HLAE Studio.

You can also toggle the overlay using the \`mirv_overlay\` console command.

HLAE Studio brings the fork's additional tools together in one workspace, so you don't have to navigate through dozens of console commands to use them.

## 3. Make yourself comfortable

When first opened, the overlay may occupy the entire game screen. Don't worry! You're not stuck with the default arrangement.

You can customize the workspace to suit your preferences:

- **Resize windows** to give yourself more room for the game.
- **Move and dock windows** to arrange tools wherever you find them most convenient.
- **Customize the appearance** through HLAE Settings → Appearance, including the accent color, contrast, and spacing.

Your window arrangement and appearance preferences are saved, so you don't have to set everything up again next time.

![The default HLAE Studio layout](doc/images/studio-default-layout.png)

*The default layout, with HLAE Studio, HLAE Inspector, and the Sequencer arranged across the screen.*

![A customized HLAE Studio layout](doc/images/studio-custom-layout.png)

*A customized layout with resized and repositioned windows, leaving more of the game view visible.*

## 4. Get familiar with the workspace

There are four main areas in HLAE Studio:

**Editor**

Create and edit camera paths, manage cameras and effects, and arrange shots using the Sequencer.

**Demo Library**

Browse your demos, search for gameplay events, manage bookmarks, and save interesting moments into collections.

**Playback Tools**

Access player spectating, demo playback fixes, Scene Cache and Player Repair.

**Capture**

Configure video recording, output files, recording profiles, audio, capture settings and Global Demo Playback Speed.

You don't need to learn all of these right away. Let's start with the Demo Library.

![HLAE Studio showing the Editor, Demo Library, Playback Tools, and Capture workspaces](doc/images/studio-workspaces.png)

*The four main workspaces are available from the navigation bar near the top of HLAE Studio.*

## 5. Find your first gameplay moment

The Demo Library makes it easier to find interesting moments without manually watching every demo from beginning to end.

**First, add your demos:**

1. Open the **Demo Library** workspace.
2. Go to **Library**.
3. Add the folder containing your TF2 demos.
4. Enable indexing for the demos you want to search.
5. Start indexing the pending demos.

The first indexing pass may take some time, depending on how many demos you have. Once indexed, their information is cached, so unchanged demos don't need to be processed again.

**Now search for something interesting:**

1. Open **Event search**.
2. Select a demo or search across your library.
3. Search for a player, weapon, or type of gameplay event.
4. Use the available categories and filters to narrow down your results.
5. Select an event to inspect it and jump to its location in the demo.

That's it! You can now find gameplay moments without scrubbing through entire matches manually.

![Demo Library Event search showing filters, search results, and selected event details](doc/images/demo-library-search.png)

*Event search lets you browse indexed demos, narrow results with filters, and inspect a selected event.*

## 6. Save moments worth keeping

Found something you don't want to lose?

Use **Add to collection** on a selected search result or bookmark. You can add it to an existing collection or create a new one.

Collections are a convenient way to keep track of moments you might want to use in a video later. They save references to your demos and moments rather than duplicating or modifying the original recordings.

## 7. Where to go next

Now that you've had a look around, here are some things you might want to try:

| I want to... | Start here |
| --- | --- |
| Create cinematic shots | [Creating Your First Camera Path](doc/CAMERA_PATH_GUIDE.md) |
| Build a camera sequence | [Creating Your First Camera Sequence](doc/CAMERA_SEQUENCE_GUIDE.md) |
| Create and apply camera effects | [Creating and Using Camera Effects](doc/CAMERA_EFFECTS_GUIDE.md) |
| Inspect captured scene history | [Scene Cache: Capturing and Previewing a Demo](doc/SCENE_CACHE_GUIDE.md) |
| Find more gameplay moments | [Demo Library guide](doc/DEMO_LIBRARY_GUIDE.md) |
| Save native TF2 bookmarks | [Demo Bookmarks](doc/DEMO_BOOKMARKS_GUIDE.md) |
| Organize favourite moments | [Collections](doc/DEMO_COLLECTIONS_GUIDE.md) |
| Create facial expressions and direct character gaze | [Creating Facial Expressions and Eye Direction](doc/TF2_FACIAL_ANIMATION_GUIDE.md) |
| Create slow-motion or fast-motion footage | [Global Demo Playback Speed](doc/GLOBAL_DEMO_PLAYBACK_SPEED_GUIDE.md) |
| Record and export footage | [Recording Your First Video](doc/RECORDING_GUIDE.md) |

The links above point to practical guides and focused command references. The [Documentation index](DOCUMENTATION.md) collects these alongside the deeper technical references.

Beyond these larger workflows, the fork also includes a few smaller command-driven tools. `mirv_listplayers`, `mirv_listentities`, and `mirv_listbones` expose diagnostic information for identifying players and entities and inspecting model bones. `mirv_drawentities` can overlay entity indices in the game view, which is useful when you need to identify an exact target. Cameras can be attached to an entity or one of its bones, and free-camera input includes options for moving independently of demo playback speed and interacting with visible game UI. These tools are more technical, and entity diagnostics have game/build-dependent availability; see the current [Player, entity and bone diagnostics](DOCUMENTATION.md#player-entity-and-bone-diagnostics), [Camera attachment](DOCUMENTATION.md#camera-attachment), and [Free-camera controls](DOCUMENTATION.md#free-camera-controls) references.

## You're ready!

That's all you need to know to get started.

HLAE TF2 Tools has plenty of advanced features to explore, but you don't need to learn them all at once. Start with the tools that interest you and gradually discover the rest.

**Have fun creating!**
