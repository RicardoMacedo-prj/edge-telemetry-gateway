#include <cassert>
#include <chrono>
#include <cmath>
#include "vehicle_simulation.hpp"

const std::chrono::steady_clock::time_point testStart{};
const unsigned int testSeed = 42;
const double tolerance = 0.000001;

static void set_phase(VehicleSimulation& simulation, CarState state,
                      double startSpeed, double targetSpeed, double coolantTemp, int durationSeconds)
{
    simulation.carState = state;
    simulation.stateStartedAt = testStart;
    simulation.stateDurationSeconds = durationSeconds;
    simulation.startSpeed = startSpeed;
    simulation.targetSpeed = targetSpeed;
    simulation.carStatus = {800.0 + startSpeed * 28.0, startSpeed, coolantTemp};
}

static std::chrono::steady_clock::time_point phase_end(const VehicleSimulation& simulation)
{
    return simulation.stateStartedAt + std::chrono::seconds{simulation.stateDurationSeconds};
}

static void advance_to(VehicleSimulation& simulation, std::chrono::steady_clock::time_point& now,
                       std::chrono::steady_clock::time_point end)
{
    while (now < end)
    {
        now += std::chrono::milliseconds(100);
        update_vehicle_simulation(simulation, now);
    }
}

void test_idle_acceleration_and_cruise()
{
    VehicleSimulation simulation = create_vehicle_simulation(testStart, testSeed);
    assert(simulation.stateDurationSeconds >= 2 && simulation.stateDurationSeconds <= 5);
    update_vehicle_simulation(simulation, testStart + std::chrono::seconds(1));
    assert(simulation.carState == CarState::IDLE);
    assert(simulation.carStatus.speed == 0.0);
    assert(simulation.carStatus.rpm == 800.0);
    assert(simulation.carStatus.coolantTemp > 20.0 && simulation.carStatus.coolantTemp < 89.0);

    update_vehicle_simulation(simulation, phase_end(simulation));
    assert(simulation.carState == CarState::ACCELERATING);
    assert(simulation.stateDurationSeconds >= 6 && simulation.stateDurationSeconds <= 10);
    assert(simulation.carStatus.speed == 0.0);
    const double target = simulation.targetSpeed;
    assert(target >= 20.0 && target <= 50.0);

    // Halfway through acceleration, speed and RPM should rise together.
    const auto midpoint = simulation.stateStartedAt
        + std::chrono::milliseconds{simulation.stateDurationSeconds * 500};
    update_vehicle_simulation(simulation, midpoint);
    assert(std::abs(simulation.carStatus.speed - target / 2.0) <= tolerance);
    assert(std::abs(simulation.carStatus.rpm - (800.0 + target * 14.0)) <= tolerance);

    // A late tick should reach the target and enter cruise at the same speed.
    const auto lateTick = phase_end(simulation) + std::chrono::milliseconds(100);
    update_vehicle_simulation(simulation, lateTick);
    assert(simulation.carState == CarState::CRUISING);
    assert(simulation.stateDurationSeconds >= 2 && simulation.stateDurationSeconds <= 5);
    assert(std::abs(simulation.carStatus.speed - target) <= tolerance);
    const double cruiseRpm = simulation.carStatus.rpm;
    update_vehicle_simulation(simulation, lateTick + std::chrono::seconds(1));
    assert(std::abs(simulation.carStatus.speed - target) <= tolerance);
    assert(std::abs(simulation.carStatus.rpm - cruiseRpm) <= tolerance);
}

void test_partial_braking()
{
    VehicleSimulation simulation = create_vehicle_simulation(testStart, testSeed);
    set_phase(simulation, CarState::DECELERATING, 60.0, 40.0, 90.0, 6);

    update_vehicle_simulation(simulation, testStart + std::chrono::seconds(3));
    assert(std::abs(simulation.carStatus.speed - 50.0) <= tolerance);
    assert(std::abs(simulation.carStatus.rpm - 2200.0) <= tolerance);
    assert(simulation.carStatus.coolantTemp < 90.0 && simulation.carStatus.coolantTemp > 87.0);

    update_vehicle_simulation(simulation, phase_end(simulation));
    assert(simulation.carState == CarState::CRUISING);
    assert(std::abs(simulation.carStatus.speed - 40.0) <= tolerance);
    assert(std::abs(simulation.carStatus.rpm - 1920.0) <= tolerance);
}

void test_full_stop()
{
    VehicleSimulation simulation = create_vehicle_simulation(testStart, testSeed);
    set_phase(simulation, CarState::DECELERATING, 20.0, 0.0, 90.0, 5);

    // Check speed and RPM just before the stop.
    update_vehicle_simulation(simulation, testStart + std::chrono::milliseconds(4500));
    assert(simulation.carState == CarState::DECELERATING);
    assert(std::abs(simulation.carStatus.speed - 2.0) <= tolerance);
    assert(std::abs(simulation.carStatus.rpm - 856.0) <= tolerance);

    update_vehicle_simulation(simulation, phase_end(simulation) + std::chrono::milliseconds(100));
    assert(simulation.carState == CarState::IDLE);
    assert(simulation.carStatus.speed == 0.0);
    assert(simulation.carStatus.rpm == 800.0);
}

void test_high_load_requires_warm_cruise_at_normal_limit()
{
    VehicleSimulation coldVehicle = create_vehicle_simulation(testStart, testSeed, 1.0);
    set_phase(coldVehicle, CarState::CRUISING, 95.0, 95.0, 84.0, 2);
    update_vehicle_simulation(coldVehicle, phase_end(coldVehicle));
    assert(!coldVehicle.highLoadDrive && coldVehicle.carState == CarState::DECELERATING);
    assert(coldVehicle.stateDurationSeconds >= 3 && coldVehicle.stateDurationSeconds <= 8);

    VehicleSimulation slowerVehicle = create_vehicle_simulation(testStart, testSeed, 1.0);
    set_phase(slowerVehicle, CarState::CRUISING, 94.0, 94.0, 90.0, 2);
    update_vehicle_simulation(slowerVehicle, phase_end(slowerVehicle));
    assert(!slowerVehicle.highLoadDrive && slowerVehicle.targetSpeed <= 95.0);
}

void test_short_high_load_ends_below_coolant_alert_threshold()
{
    VehicleSimulation simulation = create_vehicle_simulation(testStart, testSeed, 1.0);
    set_phase(simulation, CarState::CRUISING, 95.0, 95.0, 85.0, 2);
    auto now = phase_end(simulation);
    update_vehicle_simulation(simulation, now);
    assert(simulation.highLoadDrive && simulation.carState == CarState::ACCELERATING);

    simulation.stateDurationSeconds = simulation.accelerationDurationRange.min();
    advance_to(simulation, now, phase_end(simulation));
    assert(simulation.carState == CarState::CRUISING);

    simulation.stateDurationSeconds = simulation.cruisingDurationRange.min();
    advance_to(simulation, now, phase_end(simulation));
    assert(simulation.carState == CarState::DECELERATING);
    // The encoder sends whole degrees, so the first alert reading is 101 C.
    assert(simulation.carStatus.coolantTemp > 85.0 && simulation.carStatus.coolantTemp < 101.0);
}

void test_long_high_load_crosses_alert_thresholds()
{
    // Start warm and choose the longest allowed acceleration and cruise.
    VehicleSimulation simulation = create_vehicle_simulation(testStart, testSeed, 1.0);
    set_phase(simulation, CarState::CRUISING, 95.0, 95.0, 90.0, 2);
    auto now = phase_end(simulation);
    update_vehicle_simulation(simulation, now);
    assert(simulation.highLoadDrive && simulation.carState == CarState::ACCELERATING);
    assert(std::abs(simulation.carStatus.speed - 95.0) <= tolerance);

    simulation.stateDurationSeconds = simulation.accelerationDurationRange.max();
    advance_to(simulation, now, phase_end(simulation));
    assert(simulation.carState == CarState::CRUISING);
    assert(std::abs(simulation.carStatus.speed - 124.0) <= tolerance);
    assert(std::abs(simulation.carStatus.rpm - 4272.0) <= tolerance);

    simulation.stateDurationSeconds = simulation.cruisingDurationRange.max();
    advance_to(simulation, now, phase_end(simulation));
    assert(simulation.carStatus.coolantTemp >= 101.0 && simulation.carStatus.coolantTemp <= 105.0);
    assert(!simulation.highLoadDrive && simulation.carState == CarState::DECELERATING);
    const double warmest = simulation.carStatus.coolantTemp;

    advance_to(simulation, now, phase_end(simulation));
    assert(simulation.carState == CarState::CRUISING && simulation.carStatus.speed <= 95.0);
    assert(simulation.carStatus.coolantTemp < warmest);
}

int main()
{
    test_idle_acceleration_and_cruise();
    test_partial_braking();
    test_full_stop();
    test_high_load_requires_warm_cruise_at_normal_limit();
    test_short_high_load_ends_below_coolant_alert_threshold();
    test_long_high_load_crosses_alert_thresholds();

    return 0;
}
