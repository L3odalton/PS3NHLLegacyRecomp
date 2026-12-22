#include "child.h"

#include <SDL3/SDL.h>

#include "plat.h"

bool Child::start(const Setup& s)
{
    stop();
    std::vector<std::string> args = { plat::utf8(s.exe) };
    args.insert(args.end(), s.args.begin(), s.args.end());
    std::vector<const char*> argv;
    for (const std::string& a : args) argv.push_back(a.c_str());
    argv.push_back(nullptr);
    SDL_Environment* env = SDL_CreateEnvironment(true);
    for (const auto& [k, v] : s.env) SDL_SetEnvironmentVariable(env, k.c_str(), v.c_str(), true);
    auto file = [](const std::filesystem::path& f) { return f.empty() ? nullptr : SDL_IOFromFile(plat::utf8(f).c_str(), "wb"); };
    SDL_IOStream *out = s.talk ? nullptr : file(s.out), *err = file(s.err);

    const SDL_PropertiesID o = SDL_CreateProperties();
    SDL_SetPointerProperty(o, SDL_PROP_PROCESS_CREATE_ARGS_POINTER, argv.data());
    SDL_SetPointerProperty(o, SDL_PROP_PROCESS_CREATE_ENVIRONMENT_POINTER, env);
    SDL_SetStringProperty(o, SDL_PROP_PROCESS_CREATE_WORKING_DIRECTORY_STRING, plat::utf8(s.dir).c_str());
    SDL_SetBooleanProperty(o, SDL_PROP_PROCESS_CREATE_BACKGROUND_BOOLEAN, true);   // no console window
    if (s.talk) {
        SDL_SetNumberProperty(o, SDL_PROP_PROCESS_CREATE_STDIN_NUMBER, SDL_PROCESS_STDIO_APP);
        SDL_SetNumberProperty(o, SDL_PROP_PROCESS_CREATE_STDOUT_NUMBER, SDL_PROCESS_STDIO_APP);
    } else if (out) {
        SDL_SetNumberProperty(o, SDL_PROP_PROCESS_CREATE_STDOUT_NUMBER, SDL_PROCESS_STDIO_REDIRECT);
        SDL_SetPointerProperty(o, SDL_PROP_PROCESS_CREATE_STDOUT_POINTER, out);
    }
    if (err) {
        SDL_SetNumberProperty(o, SDL_PROP_PROCESS_CREATE_STDERR_NUMBER, SDL_PROCESS_STDIO_REDIRECT);
        SDL_SetPointerProperty(o, SDL_PROP_PROCESS_CREATE_STDERR_POINTER, err);
    }
    p = SDL_CreateProcessWithProperties(o);
    SDL_DestroyProperties(o);
    SDL_DestroyEnvironment(env);
    if (out) SDL_CloseIO(out);
    if (err) SDL_CloseIO(err);
    talk = s.talk;
    eof = !s.talk;
    text.clear();
    return p != nullptr;
}

bool Child::line(std::string& l)
{
    if (!p) return false;
    if (!eof) {
        SDL_IOStream* in = SDL_GetProcessOutput(p);
        char b[4096];
        for (size_t n; in && (n = SDL_ReadIO(in, b, sizeof b)) > 0;) text.append(b, n);
        eof = !in || SDL_GetIOStatus(in) != SDL_IO_STATUS_NOT_READY;
    }
    const size_t nl = text.find('\n');
    if (nl == std::string::npos && (!eof || text.empty())) return false;
    l = text.substr(0, nl);
    text.erase(0, nl == std::string::npos ? nl : nl + 1);
    if (!l.empty() && l.back() == '\r') l.pop_back();
    return true;
}

bool Child::ended(int& code)
{
    if (!p || !eof || !text.empty() || !SDL_WaitProcess(p, false, &code)) return false;
    code = plat::exit_code(pid(), code);
    SDL_DestroyProcess(p);
    p = nullptr;
    return true;
}

int Child::pid() const
{
    return p ? (int)SDL_GetNumberProperty(SDL_GetProcessProperties(p), SDL_PROP_PROCESS_PID_NUMBER, 0) : 0;
}

void Child::stop()
{
    if (!p) return;
    if (talk) if (SDL_IOStream* in = SDL_GetProcessInput(p)) SDL_CloseIO(in);
    SDL_DestroyProcess(p);
    p = nullptr;
}
