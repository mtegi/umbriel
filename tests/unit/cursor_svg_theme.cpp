#include "check.h"
#include "input/cursor_svg.h"

#include <filesystem>
#include <fstream>
#include <string>

extern "C" {
#include <wlr/types/wlr_buffer.h>
}

namespace {

  void writeFile(const std::filesystem::path& path, std::string_view contents) {
    std::filesystem::create_directories(path.parent_path());
    std::ofstream out(path, std::ios::binary);
    out << contents;
  }

  std::filesystem::path makeThemeDir(const std::string& name) {
    const auto dir = std::filesystem::temp_directory_path() / ("umbriel-cursor-svg-test-" + name);
    std::filesystem::remove_all(dir);
    std::filesystem::create_directories(dir);
    return dir;
  }

  constexpr std::string_view kFrameSvg =
      R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24"><rect width="24" height="24" fill="#000"/></svg>)svg";

  uint32_t pixelAt(wlr_buffer* buffer, int x, int y) {
    void* data = nullptr;
    uint32_t format = 0;
    size_t stride = 0;
    CHECK(wlr_buffer_begin_data_ptr_access(buffer, WLR_BUFFER_DATA_PTR_ACCESS_READ, &data, &format, &stride));
    const auto* row = reinterpret_cast<const uint32_t*>(static_cast<const unsigned char*>(data) + y * stride);
    const uint32_t pixel = row[x];
    wlr_buffer_end_data_ptr_access(buffer);
    return pixel;
  }

} // namespace

UMBRIEL_TEST(cursorSvgThemeStaticCursor) {
  const auto dir = makeThemeDir("static");
  writeFile(dir / "left_ptr.svg", kFrameSvg);
  writeFile(dir / "theme.toml", "[cursor.left_ptr]\nhotspot_x = 0.5\nhotspot_y = 0.5\n");

  umbriel::SvgCursorTheme theme(dir.string());
  CHECK(theme.valid());
  const auto* image = theme.image("left_ptr", 24);
  CHECK(image != nullptr);
  CHECK_EQ(image->frameCount, 1);
  CHECK_EQ(image->frameDelayMs, 0);
  CHECK_EQ(image->pixelHeight, 96); // 24 logical * 4x supersample
  CHECK(theme.image("missing", 24) == nullptr);

  std::filesystem::remove_all(dir);
}

UMBRIEL_TEST(cursorSvgThemeGaussianBlur) {
  const auto dir = makeThemeDir("blur");
  writeFile(dir / "left_ptr.svg", R"svg(
    <svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24">
      <defs>
        <filter id="blur" x="-100%" y="-100%" width="300%" height="300%">
          <feGaussianBlur stdDeviation="1"/>
        </filter>
      </defs>
      <rect x="8" y="8" width="8" height="8" fill="#000" filter="url(#blur)"/>
    </svg>
  )svg");
  writeFile(dir / "theme.toml", "[theme]\nhotspot_x = 0.25\nhotspot_y = 0.5\n");

  umbriel::SvgCursorTheme theme(dir.string());
  const auto* image = theme.image("default", 24);
  CHECK(image != nullptr);
  CHECK_EQ(image->hotspotX, 6);
  CHECK_EQ(image->hotspotY, 12);

  const uint32_t insideAlpha = pixelAt(image->buffer, 48, 48) >> 24;
  const uint32_t outsideAlpha = pixelAt(image->buffer, 30, 48) >> 24;

  CHECK(insideAlpha > 200);
#if UMBRIEL_HAS_CURSOR_LIBRSVG
  CHECK(outsideAlpha > 0 && outsideAlpha < insideAlpha);
#else
  CHECK_EQ(outsideAlpha, 0u);
#endif

  std::filesystem::remove_all(dir);
}

UMBRIEL_TEST(cursorSvgThemeDotEffects) {
  umbriel::SvgCursorTheme theme("tests/fixtures/cursor-svg-effects");
  CHECK(theme.valid());
  const auto* image = theme.image("default", 48);
#if UMBRIEL_HAS_CURSOR_LIBRSVG
  CHECK(image != nullptr);
  CHECK_EQ(image->pixelWidth, 192);
  CHECK_EQ(image->pixelHeight, 192);
  CHECK_EQ(image->hotspotX, 17);
  CHECK_EQ(image->hotspotY, 17);
  const auto xwayland = theme.xwaylandImage("default", 48);
  CHECK(xwayland.has_value());
  CHECK_EQ(xwayland->pixelWidth, 48);
  CHECK_EQ(xwayland->pixelHeight, 48);
  CHECK_EQ(xwayland->hotspotX, 17);
  CHECK_EQ(xwayland->hotspotY, 17);

  for (const auto* render : {image, &*xwayland}) {
    const int zoom = render->pixelWidth / 48;
    // The Gaussian halo spreads past the cyan circle's left edge.
    const uint32_t halo = pixelAt(render->buffer, 4 * zoom, 17 * zoom);
    CHECK(halo >> 24 > 20 && halo >> 24 < 150);
    CHECK((halo & 0xffu) > ((halo >> 16) & 0xffu));
    // The drop shadow is orange at its offset center, away from the opaque dot.
    const uint32_t shadow = pixelAt(render->buffer, 27 * zoom, 26 * zoom);
    CHECK(shadow >> 24 > 240);
    CHECK(((shadow >> 16) & 0xffu) > 240);
    CHECK(((shadow >> 8) & 0xffu) > 60);
    CHECK((shadow & 0xffu) < 40);
    // The yellow side has more green and less blue than the magenta side.
    const uint32_t left = pixelAt(render->buffer, 13 * zoom, 17 * zoom);
    const uint32_t right = pixelAt(render->buffer, 21 * zoom, 17 * zoom);
    CHECK(((left >> 8) & 0xffu) > ((right >> 8) & 0xffu) + 80u);
    CHECK((left & 0xffu) + 50u < (right & 0xffu));
    CHECK_EQ(pixelAt(render->buffer, 41 * zoom, 7 * zoom), 0u);
  }
#else
  CHECK(image == nullptr); // The built-in renderer falls back for a gradient.
#endif
}

UMBRIEL_TEST(cursorSvgThemeMissingArtworkFallsBack) {
  const auto dir = makeThemeDir("missing-artwork");
  writeFile(dir / "theme.toml", "[theme]\nhotspot_x = 0\nhotspot_y = 0\n");
  writeFile(dir / "visible.svg", kFrameSvg);
  writeFile(dir / "empty.svg", R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24"/>)svg");
  writeFile(dir / "malformed.svg", R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24">)svg");
  writeFile(dir / "missing-symbol.svg", R"svg(
    <svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24"><use href="#missing"/></svg>
  )svg");
  writeFile(dir / "external.svg", R"svg(
    <svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24">
      <image href="visible.svg" width="24" height="24"/>
    </svg>
  )svg");

  umbriel::SvgCursorTheme theme(dir.string());
  CHECK(theme.image("visible", 24) != nullptr);
  for (auto name : {"empty", "malformed", "missing-symbol", "external"}) {
    CHECK(theme.image(name, 24) == nullptr);
    CHECK(!theme.xwaylandImage(name, 24).has_value());
  }

  std::filesystem::remove_all(dir);
}

UMBRIEL_TEST(cursorSvgThemeFrameSequence) {
  const auto dir = makeThemeDir("frames");
  writeFile(dir / "spin" / "f0.svg", kFrameSvg);
  writeFile(dir / "spin" / "f1.svg", kFrameSvg);
  writeFile(
      dir / "theme.toml",
      "[cursor.spin]\n"
      "hotspot_x = 0.25\nhotspot_y = 0.75\n"
      "frames = [\"spin/f0.svg\", \"spin/f1.svg\"]\n"
      "delays = [50, 150]\n"
  );

  umbriel::SvgCursorTheme theme(dir.string());
  CHECK(theme.valid());

  const auto* first = theme.image("spin", 24);
  CHECK(first != nullptr);
  CHECK_EQ(first->frameCount, 2);
  CHECK_EQ(first->frame, 0);
  CHECK_EQ(first->frameDelayMs, 50);

  const auto* second = theme.imageFrame("spin", 24, 1);
  CHECK(second != nullptr);
  CHECK_EQ(second->frame, 1);
  CHECK_EQ(second->frameDelayMs, 150);
  CHECK(second->buffer != first->buffer); // distinct frame renders

  // Out-of-range frames clamp; hotspot is shared across frames.
  const auto* clamped = theme.imageFrame("spin", 24, 99);
  CHECK(clamped != nullptr);
  CHECK_EQ(clamped->frame, 1);
  CHECK_EQ(clamped->hotspotX, first->hotspotX);

  std::filesystem::remove_all(dir);
}

UMBRIEL_TEST(cursorSvgThemeRejectsBadFrames) {
  const auto dir = makeThemeDir("badframes");
  writeFile(dir / "f0.svg", kFrameSvg);
  // Traversal and missing files must not load.
  writeFile(
      dir / "theme.toml",
      "[cursor.evil]\n"
      "hotspot_x = 0\nhotspot_y = 0\n"
      "frames = [\"f0.svg\", \"../outside.svg\"]\n"
  );

  umbriel::SvgCursorTheme theme(dir.string());
  CHECK(theme.valid());
  CHECK(theme.image("evil", 24) == nullptr);

  std::filesystem::remove_all(dir);
}

UMBRIEL_TEST(cursorSvgThemeFrameDefaultDelay) {
  const auto dir = makeThemeDir("defaultdelay");
  writeFile(dir / "f0.svg", kFrameSvg);
  writeFile(dir / "f1.svg", kFrameSvg);
  writeFile(
      dir / "theme.toml",
      "[theme]\nhotspot_x = 0\nhotspot_y = 0\n"
      "[cursor.spin]\n"
      "frames = [\"f0.svg\", \"f1.svg\"]\n"
  );

  umbriel::SvgCursorTheme theme(dir.string());
  const auto* image = theme.image("spin", 24);
  CHECK(image != nullptr);
  CHECK_EQ(image->frameCount, 2);
  CHECK_EQ(image->frameDelayMs, 100); // kDefaultFrameDelayMs

  std::filesystem::remove_all(dir);
}

UMBRIEL_TEST(cursorSvgThemeScalableLayout) {
  const auto dir = makeThemeDir("scalable");
  // KDE/GNOME cursors_scalable layout: <theme>/cursors_scalable/<name>/ with
  // SVG frames and a metadata.json hotspot in nominal-size pixels.
  writeFile(dir / "cursors_scalable" / "left_ptr" / "left_ptr.svg", kFrameSvg);
  writeFile(
      dir / "cursors_scalable" / "left_ptr" / "metadata.json",
      R"json([{"filename": "left_ptr.svg", "hotspot_x": 2, "hotspot_y": 2, "nominal_size": 24}])json"
  );
  // Alias via symlink, as KDE themes provide for alternate names.
  std::filesystem::create_directory_symlink(
      dir / "cursors_scalable" / "left_ptr", dir / "cursors_scalable" / "default"
  );
  writeFile(dir / "cursors_scalable" / "wait" / "w0.svg", kFrameSvg);
  writeFile(dir / "cursors_scalable" / "wait" / "w1.svg", kFrameSvg);
  writeFile(
      dir / "cursors_scalable" / "wait" / "metadata.json",
      R"json([{"filename": "w0.svg", "hotspot_x": 12, "hotspot_y": 12, "nominal_size": 24},
              {"filename": "w1.svg", "hotspot_x": 12, "hotspot_y": 12, "nominal_size": 24}])json"
  );

  umbriel::SvgCursorTheme theme(dir.string());
  CHECK(theme.valid());

  const auto* arrow = theme.image("left_ptr", 24);
  CHECK(arrow != nullptr);
  CHECK_EQ(arrow->frameCount, 1);
  CHECK_EQ(arrow->pixelHeight, 96);
  // hotspot 2/24 normalized -> 8 of 96 texture px scaled back to logical 24.
  CHECK_EQ(arrow->hotspotX, 2);

  const auto* alias = theme.image("default", 24);
  CHECK(alias != nullptr);

  const auto* animated = theme.image("wait", 24);
  CHECK(animated != nullptr);
  CHECK_EQ(animated->frameCount, 2);
  CHECK_EQ(animated->frameDelayMs, 100); // no delay fields -> default

  std::filesystem::remove_all(dir);
}

int main() { return RUN_TESTS(); }
