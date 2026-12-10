#include "SharedMemoryRegion.h"

#if defined (_WIN32)
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #ifndef WIN32_LEAN_AND_MEAN
  #define WIN32_LEAN_AND_MEAN
 #endif
 #include <windows.h>
#else
 #include <cerrno>
 #include <cstring>
 #include <fcntl.h>
 #include <sys/mman.h>
 #include <sys/stat.h>
 #include <unistd.h>
#endif

namespace am
{
unsigned long processIdOfThisProcess() noexcept
{
   #if defined (_WIN32)
    return (unsigned long) GetCurrentProcessId();
   #else
    return (unsigned long) getpid();
   #endif
}

#if defined (_WIN32)

SharedMemoryRegion::SharedMemoryRegion (const char* name, size_t sizeInBytes)
{
    const auto size64 = (unsigned long long) sizeInBytes;

    mappingHandle = CreateFileMappingA (INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE,
                                        (DWORD) (size64 >> 32), (DWORD) (size64 & 0xffffffffull), name);

    if (mappingHandle == nullptr)
    {
        error = "CreateFileMapping failed (" + std::to_string (GetLastError()) + ")";
        return;
    }

    data = MapViewOfFile (mappingHandle, FILE_MAP_ALL_ACCESS, 0, 0, sizeInBytes);

    if (data == nullptr)
    {
        error = "MapViewOfFile failed (" + std::to_string (GetLastError()) + ")";
        CloseHandle (mappingHandle);
        mappingHandle = nullptr;
        return;
    }

    size = sizeInBytes;
}

SharedMemoryRegion::~SharedMemoryRegion()
{
    if (data != nullptr)
        UnmapViewOfFile (data);

    if (mappingHandle != nullptr)
        CloseHandle (mappingHandle);
}

#else

SharedMemoryRegion::SharedMemoryRegion (const char* name, size_t sizeInBytes)
{
    const int fd = shm_open (name, O_RDWR | O_CREAT, 0600);

    if (fd < 0)
    {
        error = std::string ("shm_open failed: ") + std::strerror (errno);
        return;
    }

    struct stat st {};

    if (fstat (fd, &st) != 0)
    {
        error = std::string ("fstat failed: ") + std::strerror (errno);
        close (fd);
        return;
    }

    if (st.st_size == 0)
    {
        // On macOS ftruncate works only once per object; if another process won
        // the race it fails, so re-check the size rather than the return value.
        (void) ftruncate (fd, (off_t) sizeInBytes);

        if (fstat (fd, &st) != 0)
            st.st_size = 0;
    }

    if ((size_t) st.st_size < sizeInBytes)
    {
        error = "shared region has an unexpected size (stale layout version?)";
        close (fd);
        return;
    }

    void* ptr = mmap (nullptr, sizeInBytes, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    close (fd);

    if (ptr == MAP_FAILED)
    {
        error = std::string ("mmap failed: ") + std::strerror (errno);
        return;
    }

    data = ptr;
    size = sizeInBytes;
}

SharedMemoryRegion::~SharedMemoryRegion()
{
    if (data != nullptr)
        munmap (data, size);
}

#endif
}
