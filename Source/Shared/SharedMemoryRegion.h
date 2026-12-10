#pragma once

#include <cstddef>
#include <string>

namespace am
{
    /** Id of the current OS process. */
    unsigned long processIdOfThisProcess() noexcept;

    /** A named, zero-initialised shared-memory mapping that is visible to every
        process of the current user (POSIX shm on macOS/Linux, a pagefile-backed
        file mapping on Windows). The region is never unlinked: other processes
        may still be attached, and the OS reclaims it on reboot.
    */
    class SharedMemoryRegion
    {
    public:
        SharedMemoryRegion (const char* name, size_t sizeInBytes);
        ~SharedMemoryRegion();

        SharedMemoryRegion (const SharedMemoryRegion&) = delete;
        SharedMemoryRegion& operator= (const SharedMemoryRegion&) = delete;

        bool isValid() const noexcept          { return data != nullptr; }
        void* getData() const noexcept         { return data; }
        size_t getSize() const noexcept        { return size; }
        const std::string& getError() const    { return error; }

    private:
        void* data = nullptr;
        size_t size = 0;
        std::string error;

       #if defined (_WIN32)
        void* mappingHandle = nullptr;
       #endif
    };
}
