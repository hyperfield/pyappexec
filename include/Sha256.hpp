#ifndef PYAPPEXEC_SHA256_HPP
#define PYAPPEXEC_SHA256_HPP

#include <memory>
#include <string>
#include <string_view>

class Sha256 {
public:
    Sha256();
    ~Sha256();
    void append(std::string_view data);
    std::string hexDigest();

private:
    struct State;
    std::unique_ptr<State> state_;
};

#endif
