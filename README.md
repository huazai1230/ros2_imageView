# ROS2 Image View

A lightweight multi-camera viewer for ROS 2. It subscribes to `sensor_msgs/Image` and
`sensor_msgs/CompressedImage` topics, shows them in a configurable video-wall layout, and
records any pane to MP4.

Built with Qt 5 Widgets + OpenCV, tested on ROS 2 Jazzy / Ubuntu 24.04.

## Why this tool

On an ROV or a mobile robot there are usually several camera streams that have to be watched
at the same time — front, down-looking, manipulator, plus a few auxiliary views. Looking at
them one by one makes it hard to compare attitude, lighting or latency, and there was no way
to keep a video record of what the operator actually saw. This project targets exactly that
gap:

- **See all streams at once.** One window, video-wall style layouts, up to 36 panes, panes
  resizable with draggable splitters, double-click a pane for a full-window detail view.
- **Record what you see.** Every pane can record its own MP4 independently. Frames are padded
  by their message timestamps, so a 10 fps sensor still produces a correctly timed video.
- **Stay light on the link.** The subscriptions run on a dedicated spin thread that only copies
  messages; decoding and painting happen on the UI side at a rate adapted to the pane count, so
  a high-rate compressed stream cannot stall message intake.
- **Remember the setup.** Layout, splitter ratios and the topic of every pane come back on the
  next start, which matters when the same camera wiring is used every session.

## Compared with rqt_image_view

| | rqt_image_view | ROS2 Image View |
|---|---|---|
| Simultaneous streams | one topic at a time | configurable grid / main + side, up to 36 panes |
| Pane sizes | – | draggable splitters, ratio saved per layout |
| Video recording | single frame export only | per-pane MP4 with a background encoder |
| Runtime | rqt plugin stack (PyQt) | standalone C++ / Qt 5 binary |
| Restore on start | topic selection | geometry, layout, ratios, per-pane topics |
| Image filters | available through rqt plugins | not supported |

Both tools have their place: `rqt_image_view` is the fastest way to peek at a single topic and
to reuse existing rqt image processing plugins, while this application is aimed at multi-stream
monitoring and recording during a session.

## Features

- **Topic discovery** — image topics are merged from `X` and `X/compressed` into one entry,
  rescan automatically every 2 s. Only topics with a real publisher are listed.
- **Configurable layout** — equal grids from 1×1 up to 3×3, `1 + 2` / `1 + 3` / `1 + 5`
  main + side layouts, plus a custom rows × columns grid (up to 6×6).
- **Draggable splitters** — every layout is a tree of nested `QSplitter`s, so each pane
  can be resized; the ratio is remembered per layout.
- **Fullscreen pane** — double-click a pane to maximize it, double-click again to restore.
- **MP4 recording** — per-pane recording with a background encoder thread, frames are
  repeated by their timestamps so the video length matches real time.
- **State restore** — window geometry, layout, per-pane topics and splitter ratios are
  saved with `QSettings`.

## Dependencies

| Component | Version used |
|---|---|
| ROS 2 | Jazzy (any recent distro should work) |
| Qt | Qt 5 Widgets |
| OpenCV | 4.x (`core`, `imgproc`, `imgcodecs`, `videoio`) |
| CMake | ≥ 3.16 |
| C++ | 17 |

```bash
sudo apt install ros-jazzy-desktop qtbase5-dev libopencv-dev
```

## Build

This is a plain CMake project (not a colcon package):

```bash
source /opt/ros/jazzy/setup.bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j8
```

The same two steps are available in `.vscode/tasks.json` as the default build task.

## Run

```bash
source /opt/ros/jazzy/setup.bash
./build/ros2_imageView
```

Make sure the terminal has a valid `DISPLAY` (or Wayland session).

## Usage

### Selecting a topic

Each pane has a topic combo box. The list is refreshed automatically; the refresh button
on a pane rescans and resubscribes immediately. A topic that disappears is still shown as
`… (no publisher)` so the assignment is not lost.

### Layouts

Click **Layout** in the toolbar:

- `EQUAL GRID` — 1 × 1, 1 × 2, 2 × 1, 2 × 2, 1 × 3, 3 × 1, 2 × 3, 3 × 2, 3 × 3
- `MAIN + SIDE` — one large pane plus 2, 3 or 5 stacked small panes
- `Custom Rows / Columns…` — any grid up to 6 × 6

Switching a layout keeps the pane assignments by index: pane 0 stays pane 0, panes that no
longer fit are hidden, unsubscribed, and restored when the layout grows again.

### Recording

Select a topic and wait until an image is visible, then press the record button on the
pane. The pane border turns green while recording. Press again to stop and save.

- Output folder: toolbar folder button, defaults to `~/Videos/ros2_imageView`
- File name: `<topic>_p<pane>_<yyyyMMdd_HHmmss>.mp4`
- Codec: `mp4v`, 25 fps (the container is fixed, the source frame rate is kept by
  repeating frames according to message timestamps)

The stop button in the toolbar stops every recording at once.

### Notes

- The record button is disabled until the pane has received at least one frame.
- Recording stops automatically when the layout is switched.

## Architecture

| File | Responsibility |
|---|---|
| `src/main.cpp` | `rclcpp::init` before `QApplication`, dark Fusion palette |
| `src/main_window.h/.cpp` | toolbar, layout switching, pane pool, frame polling, recording, fullscreen pane, `QSettings` |
| `src/layout.h/.cpp` | `LayoutNode` / `LayoutSpec`, preset table, recursive `QSplitter` tree builder, per-layout splitter state |
| `src/image_pane.h/.cpp` | `ImageCanvas` (custom paint, aspect-fit, no smoothing) and the pane header (topic combo, fps/size label, refresh and record buttons) |
| `src/ros_node.h/.cpp` | ROS 2 node, topic discovery, per-pane subscriptions, message decoding |
| `src/video_recorder.h/.cpp` | `QThread` + `cv::VideoWriter`, bounded frame queue, timestamp-based frame padding |

### Data flow

```
ROS 2 spin thread                Qt UI thread                    Encoder thread
─────────────────                ─────────────                    ──────────────
Image / CompressedImage
        │  callback stores only a
        ▼  shared_ptr of the message
   RosNode::Slot  ──takeFrame()──►  decode to QImage  ──►  ImagePane::setImage()
   (mutex guarded)                        │
                                          └──►  VideoRecorder::push()  ──►  cv::VideoWriter
```

Two rules keep the GUI responsive:

1. **The spin thread never decodes.** Callbacks only copy the message into a slot and set a
   *fresh* flag, so a slow JPEG decode cannot block message intake.
2. **The UI thread only takes the newest frame.** The poll timer calls `takeFrame()` per
   pane; if no new frame arrived, nothing is decoded or repainted.

The poll interval adapts to the pane count: 30 ms (≤ 4 panes), 40 ms (5–6), 50 ms (7–9),
70 ms (> 9). Decoding happens on the UI thread, so more panes means a lower refresh rate.

### Subscription rules

- A topic is only considered usable when `get_publishers_info_by_topic()` reports at least
  one publisher. Purely subscriber-side entries (including the app's own subscriptions) are
  ignored, which avoids self-reinforcing wrong subscriptions.
- Subscriptions always use the exact topic name and type that were discovered. An unknown
  topic is not subscribed at all and retried on the next scan.

## Configuration

Settings live in `~/.config/rov/ros2_imageView.conf` (`QSettings`, org `rov`, app
`ros2_imageView`):

| Key | Meaning |
|---|---|
| `layout/id` | current layout, e.g. `grid_2x3`, `main_1_5`, `grid_4x4` |
| `layout/state/<id>` | splitter ratios of that layout |
| `pane/<n>/topic` | topic assigned to pane `n` |
| `record/dir` | MP4 output folder |
| `ui/geometry` | window geometry |

Deleting the file resets the application to a 2 × 2 layout with no topic assignments.

## Limitations

- Recording uses the `mp4v` fourcc; a system without the matching encoder shows
  `Cannot create video file …`.
- Only `sensor_msgs/Image` (rgb8/bgr8/rgba8/bgra8/mono8/mono16) and
  `sensor_msgs/CompressedImage` are supported.
- Frame decoding runs on the UI thread; large layouts (more than 9 panes) reduce the poll
  rate instead of offloading decoding.

## License

MIT — see [LICENSE](LICENSE).
