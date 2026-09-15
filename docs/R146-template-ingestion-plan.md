# Template Ingestion Plan for Big Mac

## Goal
Ingest video editing templates from various formats and convert them to Big Mac's internal `wb_vfx_node` compositor graph for real-time playback and render.

## Template Formats to Support

### 1. After Effects (.aep) — Binary, proprietary
- **Approach**: Parse via reverse engineering or use JSON export
- **Alternative**: AE can export as JSON (via Bodymovin/Lottie for motion graphics)
- **Priority**: MEDIUM — complex format, many templates available

### 2. CapCut (.json) — JSON-based template format
- **Approach**: Direct JSON parse → convert to node graph
- **Structure**: Layers, effects, keyframes, text, transitions
- **Priority**: HIGH — most meme templates use CapCut

### 3. OpenShot (.osp) — XML-based project file
- **Approach**: Parse XML → map clips/effects to Big Mac nodes
- **Structure**: Tracks, clips, transitions, effects
- **Priority**: HIGH — open source, well-documented

### 4. Shotcut (.mlt) — XML-based MLT framework
- **Approach**: Parse MLT XML → map filters/producers to nodes
- **Structure**: Playlist, filters, transitions, tractor
- **Priority**: HIGH — MLT is widely used

### 5. Kdenlive (.kdenlive) — XML-based project file
- **Approach**: Parse XML → map to Big Mac node graph
- **Structure**: Tracks, clips, effects, compositions
- **Priority**: MEDIUM — KDE ecosystem

### 6. DaVinci Resolve (.drp) — Proprietary database
- **Approach**: Export as XML/EDL from Resolve, then parse
- **Priority**: LOW — proprietary, hard to parse

### 7. Blender (.blend) — Binary with Python API
- **Approach**: Use Blender's Python API to export scene as JSON
- **Priority**: MEDIUM — good for 3D compositing

### 8. Lottie/Bodymovin (.json) — Vector animation
- **Approach**: Direct JSON parse → rasterize via Big Mac
- **Priority**: HIGH — web-friendly motion graphics

### 9. FFmpeg filter_complex scripts (.sh/.txt)
- **Approach**: Parse filter syntax → convert to node graph
- **Priority**: HIGH — native to Big Mac's render pipeline

### 10. OBS Scene Collection (.json) — Streaming scenes
- **Approach**: Parse JSON → map sources/filters to nodes
- **Priority**: MEDIUM — useful for real-time compositing

## Big Mac Internal Node Types (wb_vfx_node)

```c
typedef enum {
    VFX_NODE_SOURCE,        // Video/audio source
    VFX_NODE_TRANSFORM,     // Position, scale, rotation
    VFX_NODE_FILTER,        // Color, blur, sharpen, etc.
    VFX_NODE_TRANSITION,    // Crossfade, wipe, slide
    VFX_NODE_TEXT,          // Text overlay with font
    VFX_NODE_PARTICLE,      // Particle system
    VFX_NODE_CHROMAKEY,     // Green screen removal
    VFX_NODE_COMPOSITE,     // Layer blending
    VFX_NODE_EFFECT,        // Glitch, shake, zoom, etc.
    VFX_NODE_OUTPUT         // Final render output
} wb_vfx_node_type;
```

## Conversion Strategy

### For Each Template Format:
1. **Parse** → Extract layers, effects, keyframes, timing
2. **Map** → Convert to Big Mac's `wb_vfx_node` types
3. **Build Graph** → Create node connections (source → filter → composite → output)
4. **Store** → Save as Big Mac project (.wbus) or preset (.json)

### Example: CapCut Template → Big Mac
```json
// CapCut JSON structure (simplified)
{
  "tracks": [
    {
      "type": "video",
      "clips": [
        {
          "source": "video.mp4",
          "start": 0,
          "duration": 3.5,
          "effects": [
            {"type": "zoom", "params": {"scale": 1.2}},
            {"type": "shake", "params": {"intensity": 0.5}}
          ],
          "transform": {"x": 0, "y": 0, "scale": 1.0, "rotation": 0}
        }
      ]
    }
  ]
}
```

↓ Converts to ↓

```c
// Big Mac node graph
wb_vfx_node *source = wb_vfx_create_node(VFX_NODE_SOURCE);
wb_vfx_node *transform = wb_vfx_create_node(VFX_NODE_TRANSFORM);
wb_vfx_node *shake = wb_vfx_create_node(VFX_NODE_EFFECT);
wb_vfx_node *composite = wb_vfx_create_node(VFX_NODE_COMPOSITE);

wb_vfx_connect(source, transform);
wb_vfx_connect(transform, shake);
wb_vfx_connect(shake, composite);
```

## Template Library Organization

```
templates/
  after_effects/     — .aep project files
  capcut/            — .json template files
  openshot/          — .osp project files
  shotcut/           — .mlt project files
  kdenlive/          — .kdenlive project files
  resolve/           — .drp project files
  blender/           — .blend project files
  lottie/            — .json animation files
  ffmpeg_scripts/    — filter_complex scripts
  obs/               — .json scene collections
```

## Implementation Priority

### Phase 1: FFmpeg filter_complex (IMMEDIATE)
- Already compatible with Big Mac's render path
- Parse filter syntax → node graph
- Enables all existing ffmpeg meme filters

### Phase 2: CapCut JSON (HIGH)
- Most meme templates use CapCut
- JSON is easy to parse
- Direct mapping to Big Mac nodes

### Phase 3: OpenShot/Shotcut MLT (HIGH)
- Open source, well-documented XML
- MLT framework is C-based (like Big Mac)
- Can potentially link against MLT library

### Phase 4: Lottie/Bodymovin (MEDIUM)
- Web-friendly vector animations
- JSON format, easy to parse
- Rasterize via Big Mac's raster engine (wb_rast.c)

### Phase 5: Blender (LOW)
- 3D compositing for advanced VFX
- Python API for export
- .blend format is complex
