// The website's look (server: web/static/style.css) for ImGui: colours, text and the few
// widgets the pages use. Every widget is a navigable item, so the mouse, the keyboard and
// the controller all work, and the focused one gets a frame.
#pragma once
#include <string>

#include "imgui.h"

namespace look {
struct Colors { ImU32 bg, side, bar, panel, hover, line, edge, text, dim, accent, fill, fill_hover, error, good; };
extern Colors C;
extern bool light;
extern float S;                 // CSS pixels to screen pixels
void set_theme(bool light);
void load_fonts();
void begin_frame(float scale);

enum class Font { Regular, Bold };
ImVec2 measure(const std::string& s, float size, Font f = Font::Regular, float wrap = 0);
ImVec2 text(ImVec2 at, const std::string& s, float size, ImU32 col, Font f = Font::Regular, float wrap = 0);
std::string shorten(const std::string& s, float size, float width);   // "C:\Users\...\NHL Legacy"

enum class Kind { Primary, Quiet };
float button_width(const std::string& label);
bool button(const char* id, ImVec2 at, ImVec2 size, const std::string& label, Kind kind, bool enabled = true, float text_size = 14);
bool check(const char* id, ImVec2 at, const std::string& label, bool* v);
float check_width(const std::string& label);
void panel(ImVec2 a, ImVec2 b);
void progress(ImVec2 at, float width, double frac);
void tick(ImVec2 at, float size, ImU32 col);
enum class Icon { Sun, Moon, Minimize, Maximize, Restore, Close, Folder, File, Drive };
void icon(Icon i, ImVec2 center, ImU32 col);
bool title_button(const char* id, ImVec2 at, ImVec2 size, Icon i, bool nav);
float hint(ImVec2 right, const char* key, const char* what);          // returns its width
}  // namespace look
