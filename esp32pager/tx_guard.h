#pragma once
/*-------------------------------------------------------------------
   tx_guard.h – Freeze the FreeRTOS scheduler during bit-banged TX.

   The ESP32 WiFi task wakes roughly every 100 ms and can preempt the
   Arduino loop() for 1–5 ms.  On a dual-core ESP32-S3 the loop() runs
   on one core and WiFi on the other, so the bit timing is clean.  On
   the single-core ESP32-C3 they share one core, so WiFi preemption
   stretches/shrinks the bit timing and the pager cannot decode the
   POCSAG/FLEX frame.  Freezing the scheduler (vTaskSuspendAll) around
   the bit-bang removes the WiFi-task preemption while leaving brief
   ISRs (a few tens of µs) which the pager tolerates.
-------------------------------------------------------------------*/
#include <Arduino.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

static inline void tx_guard_begin() {
    vTaskSuspendAll();
}

static inline void tx_guard_end() {
    xTaskResumeAll();
}
