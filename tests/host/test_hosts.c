// the host table of src/hosts.c: names, the order by what was learnt
#include <stdio.h>
#include <string.h>
#include "../../src/hosts.h"

static int errors;
#define CHECK(c) do { if (!(c)) { printf("FAIL %d: %s\n", __LINE__, #c); errors++; } } while (0)

int main(void)
{
  uint8_t a, b, c, in[4], out[4], n, i;
  char name[HOST_LEN], longu[100];
  hosts_reset();
  CHECK(url_path("https://h.x/content/1/150x150.jpg") == 11);
  CHECK(url_path("https://h.x") == 0);
  a = host_add("https://a.example/content/x/150x150.jpg");
  b = host_add("https://b.example");
  c = host_add("https://c.example/");
  CHECK(a == 0 && b == 1 && c == 2);
  CHECK(host_add("https://b.example/other") == b);
  CHECK(host_add("https://a.example.org/x") == 3);       // a prefix is not the same host
  host_get(a, name);
  CHECK(!strcmp(name, "https://a.example"));
  memset(longu, 'x', sizeof longu); memcpy(longu, "https://", 8); longu[99] = 0;
  CHECK(host_add(longu) == HOST_NONE);
  in[0] = a; in[1] = b; in[2] = c; in[3] = HOST_NONE;
  n = host_order(in, 4, out, 0);
  CHECK(n == 3 && out[0] == a && out[1] == b && out[2] == c);
  host_result(c, HR_OK);                                  // c answered: first
  host_result(a, HR_FAIL);                                // a failed once: after the unknown b
  n = host_order(in, 4, out, 0);
  CHECK(n == 3 && out[0] == c && out[1] == b && out[2] == a);
  host_result(a, HR_FAIL);                                // twice: left out
  n = host_order(in, 4, out, 0);
  CHECK(n == 2 && out[0] == c && out[1] == b);
  n = host_order(in, 4, out, 1);                          // the streams keep it, last
  CHECK(n == 3 && out[2] == a);
  host_result(b, HR_MISSING);                             // no file there: no change
  n = host_order(in, 3, out, 0);
  CHECK(n == 2 && out[1] == b);
  host_result(c, HR_FAIL);                                // a good host failing: unknown again
  n = host_order(in, 3, out, 0);
  CHECK(n == 2 && out[0] == b && out[1] == c);
  in[1] = a; in[2] = a;                                   // duplicates once
  n = host_order(in, 3, out, 1);
  CHECK(n == 1 && out[0] == a);
  for (i = 0; i < 70; i++) { char u[32]; sprintf(u, "https://n%d.example", i); host_add(u); }
  CHECK(host_add("https://new.example") == HOST_NONE);
  CHECK(host_add("https://b.example") == b);
  printf("test_hosts: %d errors\n", errors);
  return errors != 0;
}
