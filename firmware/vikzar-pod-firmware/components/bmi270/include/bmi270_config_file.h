/**
 * BMI270 configuration file — EXTERNAL DEPENDENCY, deliberately not
 * provided by this repository.
 *
 * BMI270 requires a vendor-supplied binary configuration blob (~8 KB) to
 * be uploaded into its internal RAM during initialization
 * (bmi270_init(), via BMI270_REG_INIT_DATA) before the accelerometer or
 * gyroscope will produce valid data — this is not optional and not
 * something a register-level datasheet reading can substitute for. The
 * exact bytes are Bosch Sensortec's own published data (available under
 * BSD-3-Clause in their public "BMI270-Sensor-API" reference
 * repository, typically as `bmi270_config_file[]` /
 * `bmi270_maximum_fifo_config_file[]` in `bmi270.c`).
 *
 * This driver was written without access to that exact byte array in
 * this environment. Fabricating a substitute array would be actively
 * wrong — it would compile and link fine while producing silently
 * incorrect or non-functional sensor behavior on real hardware, which is
 * a worse failure mode than a build/link error. Declaring it as an
 * external dependency instead makes the gap loud: any build that doesn't
 * supply a real `bmi270_config_file.c` defining these symbols fails to
 * link, rather than shipping something that looks complete and isn't.
 *
 * To complete this dependency: add `bmi270_config_file.c` to this
 * component (see the commented-out CMakeLists.txt line) defining:
 *   const uint8_t g_bmi270_config_file[] = { ... };  // verbatim from Bosch
 *   const size_t g_bmi270_config_file_len = sizeof(g_bmi270_config_file);
 */

#ifndef VIKZAR_BMI270_CONFIG_FILE_H
#define VIKZAR_BMI270_CONFIG_FILE_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

extern const uint8_t g_bmi270_config_file[];
extern const size_t g_bmi270_config_file_len;

#ifdef __cplusplus
}
#endif

#endif /* VIKZAR_BMI270_CONFIG_FILE_H */
