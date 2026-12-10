#define _POSIX_C_SOURCE 200809L

#include <limits.h>
#include <stdint.h>
#include <string.h>
#include <unistd.h>
#include <zmq.h>
#include "common.h"

int worker(const char *directory, int slot, int ready_fd)
{
    transport_t transport;
    if (open_transport(&transport, directory, slot) != 0)
    {
        close_transport(&transport);
        close(ready_fd);
        return 1;
    }
    char ready = 1;
    if (write(ready_fd, &ready, 1) != 1)
    {
        close(ready_fd);
        close_transport(&transport);
        return 1;
    }
    close(ready_fd);
    for (;;)
    {
        zmq_msg_t message;
        zmq_msg_init(&message);
        if (zmq_msg_recv(&message, transport.input, 0) < 0)
        {
            zmq_msg_close(&message);
            break;
        }
        size_t size = zmq_msg_size(&message);
        if (size < sizeof(header_t))
        {
            zmq_msg_close(&message);
            continue;
        }
        header_t *header = zmq_msg_data(&message);
        if (header->depth < 1 || header->depth > MAX_NODES ||
            header->position < 1 || header->position > header->depth ||
            header->route[header->position] != slot)
        {
            zmq_msg_close(&message);
            continue;
        }
        if (header->reply)
        {
            --header->position;
        }
        else if (header->position < header->depth)
        {
            ++header->position;
        }
        else
        {
            header->result = 0;
            header->error = 0;
            if (header->operation == OP_EXEC)
            {
                if (header->count < 1 || header->count > MAX_NUMBERS ||
                    header->count != (size - sizeof(*header)) / sizeof(int64_t) ||
                    (size - sizeof(*header)) % sizeof(int64_t) != 0)
                {
                    header->error = 1;
                }
                else
                {
                    const unsigned char *values = (unsigned char *)header + sizeof(*header);
                    for (size_t i = 0; i < header->count; ++i)
                    {
                        int64_t value;
                        memcpy(&value, values + i * sizeof(value), sizeof(value));
                        if ((value > 0 && header->result > INT64_MAX - value) ||
                            (value < 0 && header->result < INT64_MIN - value))
                        {
                            header->error = 2;
                            break;
                        }
                        header->result += value;
                    }
                }
            }
            header->reply = 1;
            --header->position;
        }
        send_message(&transport, header->route[header->position], header,
                     header->reply ? sizeof(*header) : size);
        zmq_msg_close(&message);
    }
    close_transport(&transport);
    return 0;
}
