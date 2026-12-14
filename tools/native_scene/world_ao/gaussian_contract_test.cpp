#include "gaussian_contract.h"

#include <iostream>

struct Sampler {
    uint32_t min_filter = 5, mag_filter = 1, wrap[3]{7, 7, 7}, compare_mode = 0, compare_func = 1, reduction = 0;
    float lod_min = 0, lod_max = 0, lod_bias = 0, max_anisotropy = 1;
};

int main() {
    using namespace native_ao;
    if (gaussian_axis(80, 81, 81, horizontal_vertex, horizontal_fragment) != GaussianAxis::horizontal ||
            gaussian_axis(80, 81, 80, vertical_vertex, vertical_fragment) != GaussianAxis::vertical ||
            gaussian_axis(80, 81, 82, horizontal_vertex, horizontal_fragment) ||
            gaussian_axis(80, 81, 80, horizontal_vertex, horizontal_fragment) ||
            gaussian_axis(80, 81, 81, vertical_vertex, horizontal_fragment) ||
            gaussian_axis(80, 80, 80, horizontal_vertex, horizontal_fragment)) {
        std::cerr << "only the ordered AO pair can use the native Gaussian\n";
        return 1;
    }
    Sampler state;
    if (!gaussian_sampler(state)) return 2;
    state.wrap[0] = 1;
    if (gaussian_sampler(state)) return 3;
    state = {};
    state.min_filter = 0;
    if (gaussian_sampler(state)) return 4;
    state = {};
    state.lod_bias = 0.25f;
    if (gaussian_sampler(state)) return 5;
}
