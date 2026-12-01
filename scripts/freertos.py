# PlatformIO pre-build script: hardware FPU + FreeRTOS kernel.
#
# The STM32Cube framework package ships FreeRTOS (V10.3.1) under
# Middlewares/Third_Party/FreeRTOS, but PlatformIO does not build it.
# This script compiles the kernel, the Cortex-M4F port and heap_4, and
# switches the whole build (framework, libc, our code) to the hardware
# FPU, which the ARM_CM4F port requires.
import os

Import("env")  # noqa: F821  (provided by SCons)

FPU_FLAGS = ["-mfpu=fpv4-sp-d16", "-mfloat-abi=hard"]
env.Append(CCFLAGS=FPU_FLAGS, ASFLAGS=FPU_FLAGS, ASPPFLAGS=FPU_FLAGS, LINKFLAGS=FPU_FLAGS)  # noqa: F821

fw_dir = env.PioPlatform().get_package_dir("framework-stm32cubef4")  # noqa: F821
rtos_dir = os.path.join(fw_dir, "Middlewares", "Third_Party", "FreeRTOS", "Source")
port_dir = os.path.join(rtos_dir, "portable", "GCC", "ARM_CM4F")

env.Append(CPPPATH=[  # noqa: F821
    "$PROJECT_INCLUDE_DIR",          # FreeRTOSConfig.h
    os.path.join(rtos_dir, "include"),
    port_dir,
])

env.BuildSources(  # noqa: F821
    os.path.join("$BUILD_DIR", "FreeRTOS"),
    rtos_dir,
    src_filter=[
        "-<*>",
        "+<tasks.c>",
        "+<queue.c>",
        "+<list.c>",
        "+<event_groups.c>",
        "+<stream_buffer.c>",
        "+<timers.c>",
        "+<portable/GCC/ARM_CM4F/port.c>",
        "+<portable/MemMang/heap_4.c>",
    ],
)
