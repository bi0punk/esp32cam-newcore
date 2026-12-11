#pragma once
#include <Arduino.h>

namespace hub {

// ids: 0 reservado para snapshot; 1..MAX_CLIENTES para streams
static constexpr int SNAPSHOT_ID = 0;
static constexpr int MAX_CLIENTS = 3;

bool begin();              // crea recursos y productor; false si falta algo
bool ready();
void invalidateAll();      // invalida frames retenidos (cambio de resolución)

int  subscribe();          // devuelve id o -1
void unsubscribe(int id);

bool take(int id, uint32_t timeoutMs);   // espera frame y bloquea el buffer
void release(int id);                     // libera el buffer
bool takeLatest(uint32_t timeoutMs, uint32_t maxAgeMs = 0);  // snapshot
void invalidateSnapshot();
uint32_t ageMs(int id);                   // edad del frame retenido

const uint8_t* data(int id);
size_t size(int id);
uint32_t seq(int id);

uint32_t published();
uint32_t lastPublishMs();
int      activeClients();
void     markDelivered(int id);

struct Stats {
  uint32_t published;
  uint32_t delivered;
  uint32_t drops;
  uint32_t snapshotAgeMs;
  uint16_t clients;
  uint16_t fps;
  uint16_t stackHighWater;   // palabras libres mínimas del productor
};
Stats stats();

}  // namespace hub
