#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "hashmap.h"

#define TABLE_SIZE 256

typedef struct HashNode {
    char *key;
    char *value;
    int expiryMS;
    int64_t timeAddedMS;
    struct HashNode *next;
} HashNode;

struct HashMap {
    HashNode *table[TABLE_SIZE];
};

int64_t current_time_millis(void)
{
	struct timespec ts;
	timespec_get(&ts, TIME_UTC);
	return (int64_t)ts.tv_sec * 1000 | ts.tv_nsec / 1000000;
}

// DJB2 Hash Function (A classic, effective string hashing algorithm)
unsigned int hash(const char *str) {
    unsigned int hash = 5381;
    int c;
    while ((c = *str++)) {
        hash = ((hash << 5) + hash) + c;
    }
    return hash % TABLE_SIZE;
}

HashMap *create_hashmap() {
    HashMap *map = malloc(sizeof(HashMap));
    if (!map) {
        return NULL;
    }
    memset(map->table, 0, sizeof(map->table));
    return map;
}

int hashmap_put(HashMap *map, const char *key, const char *value, int expiry) {
    unsigned int index = hash(key);
    HashNode *current = map->table[index];

    // Check if the key already exists and update its value
    while(current != NULL){
        if(strcmp(current->key, key) == 0){
            free(current->value);
            current->value = strdup(value);
            current->expiryMS = expiry;
            current->timeAddedMS = (expiry < 0) ? 0 : current_time_millis();
            return 1;
        }
        current = current->next;
    }

    HashNode *new_node = malloc(sizeof(HashNode));
    new_node->key = strdup(key);
    new_node->value = strdup(value);
    new_node->expiryMS = expiry;
    new_node->timeAddedMS = current_time_millis();
    new_node->next = map->table[index];
    map->table[index] = new_node;
    return 0;
}

char* hashmap_get(HashMap* map, const char* key){
    unsigned int slot = hash(key);
    HashNode* current = map->table[slot];
    while(current != NULL){
        if (strcmp(current->key, key) == 0){
            return current->value;
        }
        current = current->next;
    }
    return NULL;
}

int hashmap_isExpired(HashMap *map, const char * key){
    unsigned int slot = hash(key);
    HashNode* current = map->table[slot];
    while(current != NULL){
        if (strcmp(current->key, key) == 0){
            
            if (current->expiryMS < 0)
                return -1;
    
            int64_t deadline = current->timeAddedMS + (int64_t)current->expiryMS;

            return current_time_millis() < deadline ? -1 : 0;
        }

        current = current->next;
    }
    return 0;
}

void hashmap_free(HashMap* map){
    for(int i = 0; i < TABLE_SIZE; i++){
        HashNode* current = map->table[i];
        while(current != NULL){
            HashNode* temp = current;
            current = current->next;
            free (temp->key);
            free(temp->value);
            free(temp);
        }
    }
    free(map);
}