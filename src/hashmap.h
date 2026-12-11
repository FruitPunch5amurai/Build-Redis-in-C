#ifndef HASHMAP_H
#define HASHMAP_H

typedef struct HashMap HashMap;

HashMap *create_hashmap();
int hashmap_put(HashMap *map, const char *key, const char *value, long expiry);
char *hashmap_get(HashMap *map, const char *key);
void hashmap_free(HashMap *map);
int hashmap_isExpired(HashMap *map, const char * key);

#endif