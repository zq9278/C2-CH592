# BMI220 reference

Source: https://chromium.googlesource.com/chromiumos/platform/ec/+/77155cc56f5f23ae80a6aa983b3230317d184d1d/

ChromiumOS EC shares the BMI260 driver with BMI220 (ID 0x26). The driver and common files depend on the EC platform. See driver/accelgyro_bmi260.c for configuration upload and chip checks.

The standalone bmi220_cfg.h contains the same 8192 bytes as Bosch v2.47.1, with the Bosch license embedded. Include only from the IMU driver implementation. Select this array for ID 0x26. Integrated in the FC firmware. A CH592F RAM test using the driver and SPI objects returned ID 0x26, internal status 0x01 and three six-axis samples.

Configuration SHA-256: fba203514dce0d91ed12a5dba6564b1d19f4d5ee96856ffcb3c5ff7e310e405a
