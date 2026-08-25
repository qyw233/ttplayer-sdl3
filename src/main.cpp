#include <SDL3/SDL_main.h>
#include "app/Application.h"

int main(int argc, char** argv) {
    tts::Application app;
    return app.run(argc, argv);
}
