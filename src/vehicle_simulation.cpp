#include "vehicle_simulation.hpp"
#include <algorithm>

/**
 * @brief Creates a vehicle simulation in its initial idle state.
 * @param now Start time of the first idle phase.
 * @param seed Seed for the simulator's random choices.
 * @param highLoadProbability Chance of selecting high load after an eligible cruise.
 * @return Vehicle simulation with its first idle duration selected.
 */
VehicleSimulation create_vehicle_simulation(std::chrono::steady_clock::time_point now,
                                            unsigned int seed, double highLoadProbability)
{
    VehicleSimulation simulation;
    simulation.stateStartedAt = now;
    simulation.generator.seed(seed);
    simulation.chooseHighLoad = std::bernoulli_distribution(highLoadProbability);
    simulation.stateDurationSeconds = simulation.idleDurationRange(simulation.generator);
    return simulation;
}

/**
 * @brief Advances the driving state and updates the vehicle's telemetry for one tick.
 * @param simulation Vehicle state to advance.
 * @param now Time used to calculate the current state's progress.
 */
void update_vehicle_simulation(VehicleSimulation& simulation,
                               std::chrono::steady_clock::time_point now)
{
    CarStatus& carStatus = simulation.carStatus;
    std::mt19937& generator = simulation.generator;

    const double normalSpeedLimitKmh = 95.0;
    const double highLoadSpeedKmh = 124.0;
    const double highLoadCoolantTarget = 105.0;
    const double minimumHighLoadCoolantTemp = 85.0;
    const double coolantResponsePerTick = 0.01;

    const double elapsedSeconds = std::chrono::duration<double>(now - simulation.stateStartedAt).count();
    // Clamp progress so a late tick cannot overshoot the target.
    const double progress = std::clamp(elapsedSeconds / simulation.stateDurationSeconds, 0.0, 1.0);
    const bool stateFinished = progress >= 1.0;

    // Use the same interpolation to accelerate, brake, or hold speed.
    carStatus.speed = simulation.startSpeed + (simulation.targetSpeed - simulation.startSpeed) * progress;

    double targetCoolantTemp = carStatus.coolantTemp;

    switch (simulation.carState)
    {
    case CarState::IDLE:
    {
        targetCoolantTemp = 89.0;

        if (stateFinished)
        {
            simulation.carState = CarState::ACCELERATING;

            simulation.stateDurationSeconds = simulation.accelerationDurationRange(generator);

            const double speedChange = simulation.speedChangeRange(generator);
            simulation.targetSpeed = std::min(carStatus.speed + speedChange, normalSpeedLimitKmh);
        }

        break;
    }

    case CarState::CRUISING:
    {
        targetCoolantTemp = simulation.highLoadDrive ? highLoadCoolantTarget : 90.0;

        if (stateFinished)
        {
            // Occasionally extend a warm drive into a short high-load run.
            const bool canStartHighLoad = !simulation.highLoadDrive && carStatus.speed >= normalSpeedLimitKmh
                && carStatus.coolantTemp >= minimumHighLoadCoolantTemp;

            if (canStartHighLoad && simulation.chooseHighLoad(generator))
            {
                simulation.highLoadDrive = true;
                simulation.carState = CarState::ACCELERATING;
                simulation.stateDurationSeconds = simulation.accelerationDurationRange(generator);
                simulation.targetSpeed = highLoadSpeedKmh;
            }
            else if (carStatus.speed >= normalSpeedLimitKmh || simulation.chooseDeceleration(generator))
            {
                simulation.carState = CarState::DECELERATING;

                simulation.stateDurationSeconds = simulation.decelerationDurationRange(generator);

                const double speedChange = simulation.speedChangeRange(generator);
                simulation.targetSpeed = std::max(carStatus.speed - speedChange, 0.0);

                if (simulation.highLoadDrive)
                {
                    // Return to the normal speed range and let the coolant cool gradually.
                    simulation.targetSpeed = std::min(simulation.targetSpeed, normalSpeedLimitKmh);
                    simulation.highLoadDrive = false;
                }
            }
            else
            {
                simulation.carState = CarState::ACCELERATING;

                simulation.stateDurationSeconds = simulation.accelerationDurationRange(generator);

                const double speedChange = simulation.speedChangeRange(generator);
                simulation.targetSpeed = std::min(carStatus.speed + speedChange, normalSpeedLimitKmh);
            }
        }

        break;
    }

    case CarState::ACCELERATING:
    {
        targetCoolantTemp = simulation.highLoadDrive ? highLoadCoolantTarget : 94.0;

        if (stateFinished)
        {
            simulation.carState = CarState::CRUISING;

            simulation.stateDurationSeconds = simulation.cruisingDurationRange(generator);
        }
        break;
    }

    case CarState::DECELERATING:
    {
        targetCoolantTemp = 87.0;

        if (stateFinished)
        {
            // A partial slowdown returns to cruise. A full stop starts a new idle period.
            if (simulation.targetSpeed == 0.0)
            {
                simulation.carState = CarState::IDLE;
                simulation.stateDurationSeconds = simulation.idleDurationRange(generator);
            }
            else
            {
                simulation.carState = CarState::CRUISING;
                simulation.stateDurationSeconds = simulation.cruisingDurationRange(generator);
            }
        }

        break;
    }
    }

    if (stateFinished)
    {
        // Start the next phase from the speed reached in this one.
        simulation.startSpeed = carStatus.speed;
        simulation.stateStartedAt = now;
    }

    // Use a simple speed-to-RPM model with an 800 RPM idle.
    carStatus.rpm = 800.0 + carStatus.speed * 28.0;
    // Approach the state's temperature target by 1% of the remaining difference per tick.
    carStatus.coolantTemp += (targetCoolantTemp - carStatus.coolantTemp) * coolantResponsePerTick;
}
