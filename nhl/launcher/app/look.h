// The website's look (server: web/static/style.css) for ImGui: colours, text and the few
// widgets the pages use. Every widget is a navigable item, so the mouse, the keyboard and
// the controller all work, and the focused one gets a frame.
#pragma once
#include <string>
#include <vector>

#include "imgui.h"

namespace look {
struct Colors { ImU32 bg, side, bar, panel, hover, line, edge, text, dim, accent, fill, fill_hover, error, good; };
extern Colors C;
extern bool light;
extern float S;                 // CSS pixels to screen pixels
void set_theme(bool light);
// On a picture everything is drawn as in the dark theme, whatever the player chose.
struct Dark { Dark(); ~Dark(); Colors was; };
void load_fonts();
void begin_frame(float scale);

enum class Font { Regular, Bold };
ImVec2 measure(const std::string& s, float size, Font f = Font::Regular, float wrap = 0);
ImVec2 text(ImVec2 at, const std::string& s, float size, ImU32 col, Font f = Font::Regular, float wrap = 0);
std::string shorten(const std::string& s, float size, float width);   // "C:\Users\...\NHL Legacy"

std::string cut(const std::string& s, float size, float width);       // its start and "..."

enum class Kind { Primary, Quiet };
float button_width(const std::string& label);
bool button(const char* id, ImVec2 at, ImVec2 size, const std::string& label, Kind kind, bool enabled = true, float text_size = 14);
bool check(const char* id, ImVec2 at, const std::string& label, bool* v);
float check_width(const std::string& label);
void panel(ImVec2 a, ImVec2 b);
void progress(ImVec2 at, float width, double frac);
void cross(ImVec2 center, bool over);              // the X that takes something out of a list
void tick(ImVec2 at, float size, ImU32 col);
enum class Icon { Sun, Moon, Minimize, Maximize, Restore, Close, Folder, File, Drive, Play, Screen, Music, Shield, Gear, Info };
void icon(Icon i, ImVec2 center, ImU32 col);
// One of two, side by side; returns true when the choice has changed.
bool choice(const char* id, ImVec2 at, ImVec2 size, const char* a, const char* b, bool* first);
// A switch at the right end of room. All of room takes the selection and the mouse, so that up
// and down find it in a column of wider boxes; the frame is only around the switch.
bool toggle(const char* id, ImVec2 at, ImVec2 room, bool* v);
// Shows now; pressed, it opens the list of names. Returns the one that was picked, else -1.
int dropdown(const char* id, ImVec2 at, ImVec2 size, const std::string& now, const std::vector<const char*>& names, int chosen);
bool menu_item(const char* id, ImVec2 at, ImVec2 size, Icon i, const std::string& label, bool chosen);
// A line of text to type in. With a controller it is a button that opens the keyboard below;
// returns true on that and on the Enter key.
bool field(const char* id, ImVec2 at, ImVec2 size, std::string* v, const char* example, bool controller, bool capitals, bool blanks = false);
// The same for a text of several lines; writing: the keyboard writes into it.
bool note(const char* id, ImVec2 at, ImVec2 size, std::string* v, const char* example, bool controller, bool* writing);
void wordmark(ImVec2 at);         // "NHL" in silver over "LEGACY" on red, 190 x 100
void avatar(ImVec2 center, const std::string& name);
bool title_button(const char* id, ImVec2 at, ImVec2 size, Icon i, bool nav);
float hint(ImVec2 right, const char* key, const char* what);          // returns its width
}  // namespace look
