#include <stdio.h>
#include <stdlib.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <netinet/ip.h>
#include <string.h>
#include <errno.h>
#include <unistd.h>
#include <poll.h>

#include <limits.h>
#include "hashmap.h"

#define MAX_CLIENTS 32
#define EVENT_CAPACITY 64
#define BUFFER_SIZE 1024

typedef struct
{
	int cliend_fd;
	size_t length;
	char data[BUFFER_SIZE];
	char resp[BUFFER_SIZE];
} Event;

// Fixed Ring Buffer
typedef struct
{
	Event items[EVENT_CAPACITY];
	size_t head;
	size_t tail;
	size_t count;
} EventQueue;

// Helper Functions


int send_all(int fd, const char *data, size_t length)
{

	size_t sent = 0;
	while (sent < length)
	{
		ssize_t result = send(fd, data + sent, length - sent, MSG_NOSIGNAL);

		if (result < 0 && errno == EINTR)
		{
			continue;
		}
		if (result <= 0)
		{
			return -1;
		}

		sent += (size_t)result;
	}
	return 0;
}

// Event Queue functions
int enqueue(EventQueue *queue, int cliend_fd, const char *data, size_t length)
{
	if (queue->count == EVENT_CAPACITY || length > BUFFER_SIZE)
	{
		return -1;
	}

	Event *event = &queue->items[queue->tail];
	event->cliend_fd = cliend_fd;
	event->length = length;
	memcpy(event->data, data, length);

	queue->tail = (queue->tail + 1) % EVENT_CAPACITY;
	queue->count++;

	return 0;
}

int dequeue(EventQueue *queue, Event *event)
{
	if (queue->count == 0)
	{
		return 0;
	}

	*event = queue->items[queue->head];

	// Handle Response
	if (memcmp(event->data, "PING", 4) == 0)
	{
		memcpy(event->resp, "+PONG\r\n", sizeof("+PONG\r\n"));
	}

	queue->head = (queue->head + 1) % EVENT_CAPACITY;
	queue->count--;
	return 1;
}

int read_resp_integer(const char **cursor, const char *end, long *value)
{

	if (*cursor >= end)
	{
		return -1;
	}

	errno = 0;
	char *endptr = NULL;
	long parsed = strtol(*cursor, &endptr, 10);

	if (endptr == *cursor || errno == ERANGE)
	{
		return -1;
	}

	if ((size_t)(end - endptr) < 2 || memcmp(endptr, "\r\n", 2) != 0)
	{
		return -1;
	}

	*cursor = endptr + 2;
	*value = parsed;
	return 0;
}

int read_resp_bulk(const char **cursor, const char *end, char **buffer)
{
	if (*cursor >= end || **cursor != '$')
	{
		return -1;
	}

	(*cursor)++;

	long length = 0;
	if (read_resp_integer(cursor, end, &length) != 0 || length < 0)
	{
		return -1;
	}

	// Extra checks
	if ((size_t)(end - *cursor) < (size_t)length + 2)
	{
		return -1;
	}

	*buffer = malloc((size_t)length + 1);
	if (*buffer == NULL)
	{
		return -1;
	}

	memcpy(*buffer, *cursor, (size_t)length);
	(*buffer)[length] = '\0'; // Terminate
	*cursor += (size_t)length;

	if (memcmp(*cursor, "\r\n", 2) != 0)
	{
		return -1;
	}

	*cursor += 2;

	return 0;
}

int parse_redis_command(const char *data, size_t length, char ***argv_out, size_t *argc_out)
{

	if (data == NULL || length == 0 || data[0] != '*')
	{
		return -1;
	}

	const char *cursor = data + 1;
	long argc;

	if (read_resp_integer(&cursor, data + length, &argc) != 0 || argc <= 0)
	{
		return -1;
	}

	// Allocate based on number of arguments
	char **argv = calloc((size_t)argc, sizeof(*argv));
	if (argv == NULL)
	{
		return -1;
	}

	for (size_t i = 0; i < (size_t)argc; i++)
	{
		if (read_resp_bulk(&cursor, data + length, &argv[i]) != 0)
		{
			// Free already allocated strings
			for (int j = 0; j < i; i++)
			{
				free(argv[j]);
			}
			free(argv);
			return -1;
		}
	}

	*argv_out = argv;
	*argc_out = argc;

	return 0;
}

int build_response_from_event(const char *data, size_t length, char *response, size_t response_size, HashMap *hashmap)
{

	char **argv = NULL;
	size_t argc = 0;

	if (parse_redis_command(data, length, &argv, &argc) != 0)
	{
		snprintf(response, response_size, "-ERR invalid command\r\n");
		return 0;
	}

	if (strcmp(argv[0], "PING") == 0)
	{
		snprintf(response, response_size, "+PONG\r\n");
		return 0;
	}

	if (strcmp(argv[0], "ECHO") == 0)
	{
		size_t arg_length = strlen(argv[1]);
		snprintf(response, response_size, "$%zu\r\n%s\r\n", arg_length, argv[1]);
		return 0;
	}

	if (strcmp(argv[0], "SET") == 0)
	{
		if (argc == 3)
		{
			hashmap_put(hashmap, argv[1], argv[2], -1);
		}
		else if (argc == 5)
		{
			char *endptr;
			errno = 0;
			long expiry = strtol(argv[4], &endptr, 10);

			if (endptr == argv[4] || *endptr != '\0' ||
			    errno == ERANGE || expiry < 0)
			{
				snprintf(response, response_size, "-ERR invalid expire time\r\n");
				return 0;
			}

			if (strcmp(argv[3], "EX") == 0)
			{
				if (expiry > LONG_MAX / 1000)
				{
					snprintf(response, response_size, "-ERR invalid expire time\r\n");
					return 0;
				}
				hashmap_put(hashmap, argv[1], argv[2], expiry * 1000);
			}
			else if (strcmp(argv[3], "PX") == 0)
			{
				hashmap_put(hashmap, argv[1], argv[2], expiry);
			}
			else
			{
				snprintf(response, response_size, "-ERR syntax error\r\n");
				return 0;
			}
		}
		else
		{
			snprintf(response, response_size, "-ERR syntax error\r\n");
			return 0;
		}

		snprintf(response, response_size, "+OK\r\n");
		return 0;
	}

	if (strcmp(argv[0], "GET") == 0)
	{
		char *v = hashmap_get(hashmap, argv[1]);
		if (v == NULL || hashmap_isExpired(hashmap, argv[1]) == 0)
			snprintf(response, response_size, "$-1\r\n");
		else
			snprintf(response, response_size, "$%zu\r\n%s\r\n", strlen(v), v);

		return 0;
	}

	snprintf(response, response_size, "-ERR unknown command\r\n");
	return 0;
}

int main()
{
	// Disable output bufferings
	setbuf(stdout, NULL);
	setbuf(stderr, NULL);

	// You can use print statements as follows for debugging, they'll be visible when running tests.
	printf("Logs from your program will appear here!\n");

	// Uncomment the code below to pass the first stage
	//
	int server_fd, client_addr_len;
	struct sockaddr_in client_addr;

	server_fd = socket(AF_INET, SOCK_STREAM, 0);
	if (server_fd == -1)
	{
		printf("Socket creation failed: %s...\n", strerror(errno));
		return 1;
	}

	// Since the tester restarts your program quite often, setting SO_REUSEADDR
	// ensures that we don't run into 'Address already in use' errors
	int reuse = 1;
	if (setsockopt(server_fd, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse)) < 0)
	{
		printf("SO_REUSEADDR failed: %s \n", strerror(errno));
		return 1;
	}

	struct sockaddr_in serv_addr = {
		.sin_family = AF_INET,
		.sin_port = htons(6379),
		.sin_addr = {htonl(INADDR_ANY)},
	};

	if (bind(server_fd, (struct sockaddr *)&serv_addr, sizeof(serv_addr)) != 0)
	{
		printf("Bind failed: %s \n", strerror(errno));
		return 1;
	}

	int connection_backlog = 5;
	if (listen(server_fd, connection_backlog) != 0)
	{
		printf("Listen failed: %s \n", strerror(errno));
		return 1;
	}

	printf("Waiting for a client to connect...\n");

	int clients[MAX_CLIENTS];
	for (int i = 0; i < MAX_CLIENTS; i++)
	{
		clients[i] = -1;
	}

	EventQueue queue = {0};
	struct pollfd poll_fds[MAX_CLIENTS + 1];

	poll_fds[0].fd = server_fd;
	poll_fds[0].events = POLLIN;
	poll_fds[0].revents = 0;

	HashMap *hashmap = create_hashmap();
	if (hashmap == NULL)
	{
		perror("create_hashmap");
		return 1;
	}

	while (1)
	{

		// Reset poll_fds for current loop
		for (int i = 0; i < MAX_CLIENTS; i++)
		{
			poll_fds[i + 1].fd = clients[i];
			poll_fds[i + 1].events = POLLIN;
			poll_fds[i + 1].revents = 0;
		}

		int ready = poll(poll_fds, MAX_CLIENTS + 1, -1);
		if (ready < 0)
		{
			if (errno == EINTR)
			{
				continue;
			}
			perror("Polling Error");
			return 1;
		}

		/* A readable listening socket means a client is waiting to connect. */
		if (poll_fds[0].revents & POLLIN)
		{

			// Accept any connections
			struct sockaddr_in client_addr;
			socklen_t client_addr_len = sizeof(client_addr);
			int client_fd = accept(server_fd, (struct sockaddr *)&client_addr, &client_addr_len);

			if (client_fd < 0)
			{
				perror("Failed to accept connection");
			}
			else
			{
				// Look for empty slot in clients
				int slot;
				for (slot = 0; slot < MAX_CLIENTS; slot++)
				{
					if (clients[slot] == -1)
					{
						break;
					}
				}

				if (slot == MAX_CLIENTS)
				{
					printf("No more available slots for client\n");
					close(client_fd);
				}
				else
				{
					clients[slot] = client_fd;
					printf("Client Connected\n");
				}
			}
		}

		/* Read from clients that poll() reported as ready. */
		for (int i = 0; i < MAX_CLIENTS; i++)
		{
			int client_fd = clients[i];
			short events = poll_fds[i + 1].revents;

			if (client_fd == -1 || !(events & (POLLIN | POLLHUP | POLLERR)))
			{
				continue;
			}

			char buffer[BUFFER_SIZE];
			ssize_t bytes_read = recv(client_fd, buffer, sizeof(buffer), 0);

			if (bytes_read > 0)
			{
				if (enqueue(&queue, client_fd, buffer, (size_t)bytes_read) < 0)
				{
					fprintf(stderr, "Event queue is full \n");
					return 1;
				}
			}
			else
			{
				if (bytes_read < 0)
				{
					perror("Unable to read bytes \n");
				}

				close(client_fd);
				clients[i] = -1;
			}
		}

		/* Process queued events. For now, every event gets the same response. */
		Event event;
		while (dequeue(&queue, &event))
		{
			char response[BUFFER_SIZE] = {0};
			build_response_from_event(event.data, event.length, response, sizeof(response), hashmap);

			if (send_all(event.cliend_fd, response, strlen(response)) < 0)
			{
				perror("send");
				for (int i = 0; i < MAX_CLIENTS; i++)
				{
					if (clients[i] == event.cliend_fd)
					{
						close(clients[i]);
						clients[i] = -1;
						break;
					}
				}
			}
		}
	}

	close(server_fd);

	return 0;
}
