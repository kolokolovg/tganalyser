#include "app.h"
#include <iostream>

int main(int argc, char* argv[]) {
    try {
        Options opts = parse_args(argc, argv);
        App app(opts);
        return app.run();
    } catch (const std::exception& e) {
        std::cerr << "Fatal error: " << e.what() << std::endl;
        return 1;
    }
}
