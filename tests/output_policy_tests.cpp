#include "modern_asio/output_policy.hpp"
using namespace modern_asio;
static_assert(output_path(0,48000,2)==OutputPath::native);
static_assert(output_path(48000,48000,2)==OutputPath::native);
static_assert(output_path(44100,44100,8)==OutputPath::native);
static_assert(output_path(44100,48000,2)==OutputPath::shared_src);
static_assert(output_path(48000,44100,2)==OutputPath::shared_src);
static_assert(output_path(48000,44100,1)==OutputPath::unavailable);
static_assert(output_path(0,48000,1)==OutputPath::unavailable);
static_assert(output_path(0,0,2)==OutputPath::unavailable);
static_assert(output_path(48000,96000,2)==OutputPath::unavailable);
static_assert(output_path(48000,48000,9)==OutputPath::unavailable);
int main() {}
