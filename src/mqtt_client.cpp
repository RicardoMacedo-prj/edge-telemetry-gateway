#include "mqtt_client.hpp"
#include <atomic>
#include <iostream>
#include <string>
#include <mosquitto.h>
#include <mutex>
#include "storage.hpp"
#include "nlohmann/json.hpp"


// Maps the pending MQTT message ID to the first and last SQLite record IDs in that batch.
std::unordered_map<int, std::pair<int, int>> batch_ids;
std::mutex batch_mutex;
// True when the pending batch has a PUBACK and still needs SQLite cleanup.
bool puback_received = false;

/**
 * @brief Callback triggered when broker acknowledges connection.
 */
void on_connect(struct mosquitto * /*mosq*/, void *userdata, int rc)
{
    // rc == 0 indicates successful MQTT connection acceptance
    if (rc == 0)
    {
        auto *is_connected = static_cast<std::atomic<bool> *>(userdata);
        *is_connected = true;
        std::cout << "[Gateway] Connected to the MQTT broker." << std::endl;
    }
    else
    {
        std::cerr << "[Gateway] Failed to connect to the MQTT broker." << std::endl;
    }
}

/**
 * @brief Callback triggered when broker connection drops.
 */
void on_disconnect(struct mosquitto * /*mosq*/, void *userdata, int /*rc*/)
{
    auto *is_connected = static_cast<std::atomic<bool> *>(userdata);
    *is_connected = false;
    std::cout << "[Gateway] Disconnected from the MQTT broker." << std::endl;
}

/**
 * @brief Attempts to delete the SQLite records for the acknowledged telemetry batch.
 */
void on_publish(struct mosquitto * /*mosq*/, void *userdata, int mid)
{
    int first_id = 0;
    int last_id = 0;

    std::lock_guard<std::mutex> lock(batch_mutex);
    auto it = batch_ids.find(mid);

    if (it != batch_ids.end())
    {
        first_id = it->second.first;
        last_id = it->second.second;
        puback_received = true;
    }
    else
    {
        return;
    }

    if (remove_sent_data(first_id, last_id))
    {
        batch_ids.erase(mid);
        puback_received = false;
    }
}

/**
 * @brief Publishes the next telemetry batch once the previous batch has been deleted from SQLite.
 *
 * @param mosq Active Mosquitto client instance.
 * @param max_chunk_size Maximum number of records to retrieve in the batch.
 */
void send_telemetry(struct mosquitto *mosq, int max_chunk_size)
{
    // Keep the callback from looking up the message ID before the batch is registered.
    std::lock_guard<std::mutex> lock(batch_mutex);

    if (!batch_ids.empty())
    {
        // Still waiting for the current batch's PUBACK.
        if (!puback_received)
        {
            return;
        }

        // The broker already acknowledged this batch. Retry the failed SQLite deletion.
        auto it = batch_ids.begin();
        if (!remove_sent_data(it->second.first, it->second.second))
        {
            return;
        }

        batch_ids.erase(it);
        puback_received = false;
    }

    auto result = get_data_to_publish(max_chunk_size);

    if (result.data.empty())
    {
        return;
    }

    // Serialize telemetry records into a JSON array
    using json = nlohmann::json;
    json records = json::array();
    for (const auto& record : result.data)
    {
        records.push_back({
            {"id", record.id},
            {"timestamp", record.timestamp},
            {"rpm", record.rpm},
            {"speed", record.speed},
            {"coolantTemp", record.coolantTemp}
        });
    }

    std::string payload = records.dump();
    
    int mid = 0;
    int rc = mosquitto_publish(mosq, &mid, "vehicle/telemetry", payload.length(), payload.c_str(), 1, false);

    if (rc != MOSQ_ERR_SUCCESS)
    {
        std::cerr << "Error publishing telemetry: " << mosquitto_strerror(rc) << std::endl;
    }
    else
    {
        batch_ids[mid] = {result.first_id, result.last_id};
    }

}

/**
 * @brief Publishes an alert payload to the MQTT broker.
 */
void send_alert_telemetry(struct mosquitto *mosq, double data, std::string alert_type, double threshold, long long timestamp)
{
    using json = nlohmann::json;
    json alertRecord = {
        {"alert", alert_type},
        {"value", data},
        {"threshold", threshold},
        {"timestamp", timestamp}
    };

    std::string payload = alertRecord.dump();
    
    int rc = mosquitto_publish(mosq, nullptr, "vehicle/alerts/critical", payload.length(), payload.c_str(), 1, false);

    if (rc != MOSQ_ERR_SUCCESS)
    {
        std::cerr << "Error publishing alert: " << mosquitto_strerror(rc) << std::endl;
    }
}
