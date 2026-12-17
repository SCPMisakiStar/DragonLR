#include "loader_installer.h"

#include <SDL3/SDL.h>

#include <stdio.h>
#include <mutex>
#include <string>
#include <vector>

#include "native.h"

namespace {

// ------------------------------------------------------------------------------------------------ the first start
std::mutex sPickLock;
std::string sPicked;
bool sPickDone = false;

void SDLCALL picked(void *, const char *const *list, int) {
    std::lock_guard<std::mutex> lock(sPickLock);
    sPicked = list != NULL && list[0] != NULL ? list[0] : "";
    sPickDone = true;
}

void draw(SDL_Renderer *r, const std::vector<std::string> &lines) {
    int w = 0, h = 0;
    SDL_GetRenderOutputSize(r, &w, &h);
    float scale = h / 240.0f < 1.0f ? 1.0f : h / 240.0f;
    SDL_SetRenderScale(r, scale, scale);
    SDL_SetRenderDrawColor(r, 12, 16, 32, 255);
    SDL_RenderClear(r);
    SDL_SetRenderDrawColor(r, 255, 255, 255, 255);
    float y = 24;
    for (const std::string &l : lines) {
        // (the built-in font is 8 x 8: long lines are cut to the screen's width)
        size_t per = (size_t)((w / scale - 24) / 8);
        for (size_t at = 0; at == 0 || at < l.size(); at += per ? per : 1) {
            SDL_RenderDebugText(r, 12, y, l.substr(at, per).c_str());
            y += 14;
        }
    }
    SDL_RenderPresent(r);
}

// true: the data is there; false: the player left.
bool install(const std::string &root, const std::string &requestedIso, const std::string &installName) {
    if (!SDL_Init(SDL_INIT_VIDEO)) {
        fprintf(stderr, "bt3: SDL: %s\n", SDL_GetError());
        SDL_Quit();
        return false;
    }
    SDL_Window *window = NULL;
    SDL_Renderer *renderer = NULL;
    if (!SDL_CreateWindowAndRenderer("Tenkaichi 3", 1280, 720, SDL_WINDOW_FULLSCREEN, &window, &renderer)) {
        fprintf(stderr, "bt3: window: %s\n", SDL_GetError());
        if (renderer != NULL) SDL_DestroyRenderer(renderer);
        if (window != NULL) SDL_DestroyWindow(window);
        SDL_Quit();
        return false;
    }
    std::string status, error;
    bool picking = false, working = false, done = false, quit = false;
    if (!requestedIso.empty()) {
        working = true;
        status = "Abriendo la ISO seleccionada...";
        if (!Native_Start(root, requestedIso, "", installName)) {
            working = false;
            error = "No se pudo iniciar el proceso de instalación.";
        }
    }
    while (!done && !quit) {
        SDL_Event e;
        while (SDL_PollEvent(&e)) {
            if (e.type == SDL_EVENT_QUIT || (e.type == SDL_EVENT_KEY_DOWN && e.key.key == SDLK_AC_BACK)) {
                quit = true;
            } else if ((e.type == SDL_EVENT_FINGER_UP || e.type == SDL_EVENT_GAMEPAD_BUTTON_UP) && !picking && !working) {
                {
                    std::lock_guard<std::mutex> lock(sPickLock);
                    sPickDone = false;
                }
                picking = true;
                error.clear();
                SDL_ShowOpenFileDialog(picked, NULL, window, NULL, 0, NULL, false);
            }
        }
        if (picking) {
            std::lock_guard<std::mutex> lock(sPickLock);
            if (sPickDone) {
                picking = false;
                if (!sPicked.empty()) {
                    working = true;
                    status = "Abriendo la ISO...";
                    SDL_DisableScreenSaver();
                    if (!Native_Start(root, sPicked, "", installName)) {
                        working = false;
                        error = "No se pudo iniciar el proceso de instalación.";
                    }
                }
            }
        }
        std::string line;
        while (Native_Poll(line)) {
            fprintf(stderr, "bt3: setup: %s\n", line.c_str());
            if (line.rfind("@done", 0) == 0) {
                done = true;
            } else if (line.rfind("@stopped ", 0) == 0) {
                error = line.substr(9);
                working = false;
            } else if (line.rfind("@note ", 0) == 0) {
                status = "Copiando: " + line.substr(6);
            } else if (line.rfind("@step ", 0) == 0) {
                status = line.substr(6);
            }
        }
        std::vector<std::string> lines = {"Dragon Ball Z Budokai Tenkaichi 3", "Port para Android (en pruebas)", ""};
        if (working) {
            lines.insert(lines.end(), {"Preparando los datos del juego.", "No cierres la app ni apagues la pantalla.", "", status});
        } else {
            lines.insert(lines.end(), {"Toca la pantalla y elige tu ISO:", "version USA (SLUS-21678), sin modificar, formato .iso", "",
                                       "Necesitas varios GB libres."});
            if (!error.empty()) {
                // the installer writes line breaks as the two characters \n
                lines.push_back("");
                for (size_t a = 0; a <= error.size();) {
                    size_t b = error.find("\\n", a);
                    lines.push_back(error.substr(a, b == std::string::npos ? b : b - a));
                    if (b == std::string::npos) {
                        break;
                    }
                    a = b + 2;
                }
            }
        }
        draw(renderer, lines);
        SDL_Delay(30);
    }
    if (!Native_Join()) {
        // Keep SDL alive if the installer worker could not be confirmed stopped.
        return false;
    }
    SDL_EnableScreenSaver();
    SDL_DestroyRenderer(renderer);
    SDL_DestroyWindow(window);
    SDL_Quit();
    return done;
}

} // namespace

bool Android_InstallGameData(const std::string &root, const std::string &requestedIso,
        const std::string &installName) {
    return install(root, requestedIso, installName);
}
