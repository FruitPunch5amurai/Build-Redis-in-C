#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "hashmap.h"

#define TABLE_SIZE 256

typedef struct HashNode {
    char *key;
    char *value;
    struct HashNode *next;
} HashNode;

struct HashMap {
    HashNode *table[TABLE_SIZE];
};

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

int hashmap_put(HashMap *map, const char *key, const char *value) {
    unsigned int index = hash(key);
    HashNode *current = map->table[index];

    // Check if the key already exists and update its value
    while(current != NULL){
        if(strcmp(current->key, key) == 0){
            free(current->value);
            current->value = strdup(value);
            return 1;
        }
        current = current->next;
    }

    HashNode *new_node = malloc(sizeof(HashNode));
    new_node->key = strdup(key);
    new_node->value = strdup(value);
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