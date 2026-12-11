#pragma once

#include <chrono>
#include <random>
#include "vehicle.hpp"

struct VehicleSimulation
{
    CarStatus carStatus{800.0, 0.0, 20.0};
    CarState carState = CarState::IDLE;
    std::chrono::steady_clock::time_point stateStartedAt = std::chrono::steady_clock::now();
    int stateDurationSeconds = 2;
    double startSpeed = 0.0;
    double targetSpeed = 0.0;
    bool highLoadDrive = false;

    // Sample the duration and any speed change once, when entering a state.
    std::mt19937 generator;
    std::uniform_int_distribution<int> idleDurationRange{2, 5};
    std::uniform_int_distribution<int> accelerationDurationRange{6, 10};
    std::uniform_int_distribution<int> cruisingDurationRange{2, 5};
    std::uniform_int_distribution<int> decelerationDurationRange{3, 8};
    std::uniform_int_distribution<int> speedChangeRange{20, 50};
    std::bernoulli_distribution chooseDeceleration{0.4};
    std::bernoulli_distribution chooseHighLoad{0.2};
};

VehicleSimulation create_vehicle_simulation(std::chrono::steady_clock::time_point now,
                                            unsigned int seed, double highLoadProbability = 0.2);

void update_vehicle_simulation(VehicleSimulation& simulation,
                               std::chrono::steady_clock::time_point now);
