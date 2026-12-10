#include "SharedMemoryRegion.h"

#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

namespace am
{
unsigned long processIdOfThisProcess() noexcept
{
    return (unsigned long) getpid();
}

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

}
