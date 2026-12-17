#pragma once
#include <Arduino.h>
#include <functional>
#include "config_data.h"
#include "config_validate.h"

namespace cfg {

void      begin();
Data&     get();
bool      save();
void      markDirty();       // guarda de forma diferida (evita desgaste de NVS)
void      loop();            // persiste si hay cambios y pasó el debounce
void      factoryReset();
const char* versionTag();   // etiqueta de la versión de configuración
uint16_t    boots();        // contador de arranques
uint32_t    revision();     // revisión durable actual
bool        dirty();        // hay cambios pendientes de persistir
bool        storageOk();    // último acceso a NVS correcto
const char* sourceName();   // record | legacy | defaults | unknown
bool        legacyBackup(); // claves v1 conservadas para rollback

// Publica y persiste una copia ya validada. Devuelve false si la escritura
// o su verificación fallan; en ese caso conserva la revisión anterior.
bool replace(const Data& d);

// Mutación atómica bajo lock: fn recibe la configuración viva, devuelve true
// si la modificó (se persiste con verificación y rollback si falla). Si fn
// devuelve false no hay cambios y se devuelve true. Devuelve false solo si la
// persistencia falló.
bool update(const std::function<bool(Data&)>& fn);

// Copia consistente de la configuración (lectores que no deban ver escrituras
// a medias).
bool snapshot(Data& out);

// Equivalentes sobre la configuración global (consola, MQTT), bajo lock.
bool applyVar(const char* var, int value);           // entero, valida y marca dirty
bool setString(const char* key, const char* value);  // cadena, valida y marca dirty
bool setRoi(int x, int y, int w, int h);             // valida la combinación completa

}  // namespace cfg
