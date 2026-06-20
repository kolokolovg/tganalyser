#pragma once

#include <string>
#include <iostream>

class ProgressLogger {
public:
    explicit ProgressLogger(bool quiet = false) : quiet_(quiet) {}

    void log(const std::string& msg) const {
        if (!quiet_) {
            std::cerr << msg << std::endl;
        }
    }

    void progress(const std::string& msg) const {
        log(msg);
    }

    bool quiet() const { return quiet_; }

private:
    bool quiet_ = false;
};
