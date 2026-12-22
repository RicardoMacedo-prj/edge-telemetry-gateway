#pragma once

#include <string>
#include <utility>
#include <vector>
#include <unordered_map>
#include "gatewayConfig.hpp"

/**
 * @brief Represents a single decoded telemetry record stored in memory.
 */
struct TelemetryRecord 
{
    int id;
    long long timestamp;
    double rpm;
    double speed;
    double coolantTemp;
};

/**
 * @brief Holds the telemetry records in a batch and its first and last record IDs.
 */
struct DataToPublish
{
    std::vector<TelemetryRecord> data;
    int first_id = 0;
    int last_id = 0;
};

/**
 * @brief Initializes the SQLite database, creating the telemetry table and enabling WAL mode.
 * @param file Database file path (defaults to "telemetry.db").
 */
void init_storage(const std::string& file = "telemetry.db");

/**
 * @brief Closes the SQLite database connection if open.
 */
void close_storage();

/**
 * @brief Counts the total number of telemetry records stored in the database.
 * @return Number of records stored in the database, or -1 on error.
 */
int count_csv_records();

/**
 * @brief Inserts a telemetry record into the database, enforcing a FIFO limit.
 * 
 * If the current record count exceeds max_storage_records, the oldest record
 * is evicted using an atomic SQL DELETE before inserting the new record.
 * 
 * @param id Unique record identifier.
 * @param timestamp Timestamp in milliseconds since Unix epoch.
 * @param rpm Engine RPM metric.
 * @param speed Vehicle speed metric (km/h).
 * @param coolantTemp Engine coolant temperature (Celsius).
 * @param max_storage_records Maximum capacity of the local buffer before FIFO eviction.
 * @return true if write succeeded, false otherwise.
 */
bool save_telemetry_csv(int id, long long timestamp, double rpm, double speed, double coolantTemp, int max_storage_records);

/**
 * @brief Reads and prints all stored telemetry records to standard output.
 */
void read_telemetry_csv();

/**
 * @brief Retrieves a batch of up to max_chunk_size telemetry records for transmission.
 * 
 * Queries records ordered by ID ascending to prepare an MQTT batch payload.
 * 
 * @param max_chunk_size Maximum number of records to retrieve in the batch (defaults to 100).
 * @return The selected records and, for a non-empty batch, its first and last record IDs.
 */
DataToPublish get_data_to_publish(int max_chunk_size = 100);

/**
 * @brief Deletes records in an acknowledged batch's inclusive ID range.
 *
 * @param first_id ID of the first record in the batch.
 * @param last_id ID of the last record in the batch.
 * @return True if the DELETE completed successfully, including when no matching rows remain.
 */
bool remove_sent_data(int first_id, int last_id);

/**
 * @brief Queries the highest existing record ID in the database.
 * 
 * Used during gateway startup so sequential ID auto-incrementing resumes correctly.
 * 
 * @return Highest record ID found, or -1 if the table is empty or on error.
 */
long long get_max_id();

/**
 * @brief Deletes all records from the telemetry database table.
 */
void clear_telemetry_csv();

