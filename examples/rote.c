#/*────────────────────────────────────────────────────────────────╗
┌┘ To the extent possible under law, Justine Tunney has waived     │
│  all copyright and related or neighboring rights to this file,   │
│  as it is written in the following disclaimers:                  │
│    • http://unlicense.org/                                       │
│    • http://creativecommons.org/publicdomain/zero/1.0/           │
╚─────────────────────────────────────────────────────────────────*/
#include <ctype.h>
#include <signal.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <termios.h>
#include <wchar.h>
#include <wctype.h>

/**
 * @fileoverview cosmopolitan flash cards viewer
 */

struct Card {
  char* qa[2];
};

atomic_int g_done;

void onsig(int sig) {
  g_done = 1;
}

void* xmalloc(int n) {
  void* p;
  if ((p = malloc(n)))
    return p;
  perror("malloc");
  exit(1);
}

void* xrealloc(void* p, int n) {
  if ((p = realloc(p, n)))
    return p;
  perror("realloc");
  exit(1);
}

void shuffle(struct Card* a, int n) {
  while (n > 1) {
    int i = rand() % n--;
    struct Card t = a[i];
    a[i] = a[n];
    a[n] = t;
  }
}

char* trim(char* s) {
  int i;
  if (s) {
    while (isspace(*s))
      ++s;
    for (i = strlen(s); i--;) {
      if (isspace(s[i])) {
        s[i] = 0;
      } else {
        break;
      }
    }
  }
  return s;
}

char* readline(FILE* f) {
  for (;;) {
    char* line = trim(fgetln(f, 0));
    if (!line)
      return 0;
    if (*line != '#')
      if (*line)
        return line;
  }
}

// decodes utf-8
wchar_t* decode(const char* s) {
  size_t n = 0;
  wchar_t* r = xmalloc((strlen(s) + 1) * sizeof(wchar_t));
  for (size_t i = 0; s[i];) {
    wint_t x = s[i++] & 255;
    if (x >= 0300) {
      x &= ((1 << (__builtin_clz(~x & 255) ^ 31)) - 1) | 3;
      for (;;) {
        wint_t y = s[i] & 255;
        if ((y & 0300) != 0200)
          break;
        ++i;
        x <<= 6;
        y &= 077;
        x |= y;
      }
    }
    r[n++] = x;
  }
  r[n] = 0;
  return r;
}

int width(const wchar_t* s, size_t n) {
  int r = 0;
  for (size_t i = 0; i < n; ++i) {
    int w = wcwidth(s[i]);
    if (w > 0)
      r += w;
  }
  return r;
}

// replaces spaces with newlines so text fits within width
int fill(wchar_t* s, int max_line_width) {
  int line_count = 1;
  int line_width = 0;
  size_t n = 0;
  for (size_t i = 0;;) {
    while (iswspace(s[i]))
      ++i;
    if (!s[i])
      break;
    size_t word = i;
    while (s[i] && !iswspace(s[i]))
      ++i;
    int word_width = width(s + word, i - word);
    if (n) {
      if (line_width + 1 + word_width > max_line_width) {
        s[n++] = '\n';
        line_width = 0;
        ++line_count;
      } else {
        s[n++] = ' ';
        ++line_width;
      }
    }
    wmemmove(s + n, s + word, i - word);
    n += i - word;
    line_width += word_width;
  }
  s[n] = 0;
  return line_count;
}

void show(const char* text, int i, int n) {

  // get pseudoteletypewriter dimensions
  struct winsize ws = {80, 25};
  tcgetwinsize(1, &ws);
  int cols = ws.ws_col;
  if (cols > (int)(ws.ws_col * .9))
    cols = ws.ws_col * .9;
  if (cols > 80)
    cols = 80;
  cols &= -2;

  // clear display
  printf("\033[H\033[J");

  // display flash card text in middle of display
  wchar_t* line = decode(text);
  int rtl = wcsdir(line, wcslen(line)) == 1;
  int line_count = fill(line, cols) + 2;
  int y = ws.ws_row / 2 - line_count / 2 + 1;
  char buf[32];
  int len = sprintf(buf, "%d/%d", i + 1, n);
  printf("\033[%d;%dH%s", y, ws.ws_col / 2 - len / 2 + 1, buf);
  y += 2;
  for (wchar_t *p = line, *next; p; p = next) {
    if ((next = wcschr(p, '\n')))
      *next++ = 0;
    size_t len = wcslen(p);
    // put right-to-left languages in the order terminals need
    wcsbidi(p, len, rtl);
    printf("\033[%d;%dH%ls", y++, ws.ws_col / 2 - width(p, len) / 2 + 1, p);
  }
  free(line);
  fflush(stdout);
}

void usage(FILE* f, const char* prog) {
  fprintf(f,
          "usage: %s FILE\n"
          "\n"
          "here's an example of what your file should look like:\n"
          "\n"
          "  # cosmopolitan flash cards\n"
          "  # california dmv drivers test\n"
          "  \n"
          "  which of the following point totals could result in "
          "your license being suspended by the dmv?\n"
          "  4 points in 12 months (middle)\n"
          "  \n"
          "  at 55 mph under good conditions a passenger vehicle can stop "
          "within\n"
          "  300 feet (not 200, not 400, middle)\n"
          "  \n"
          "  two sets of solid double yellow lines spaced two or more feet "
          "apart indicate\n"
          "  a BARRIER (do not cross unless there's an opening)\n"
          "\n"
          "more specifically, empty lines are ignored, lines starting with\n"
          "a hash are ignored, then an even number of lines must remain,\n"
          "where each two lines is a card, holding question and answer.\n",
          prog);
}

int main(int argc, char* argv[]) {

  // show help
  if (argc != 2) {
    usage(stderr, argv[0]);
    return 1;
  }
  if (!strcmp(argv[1], "-?") ||  //
      !strcmp(argv[1], "-h") ||  //
      !strcmp(argv[1], "--help")) {
    usage(stdout, argv[0]);
    return 0;
  }

  // teletypewriter is required
  if (!isatty(0) || !isatty(1)) {
    perror("isatty");
    return 2;
  }

  // load cards
  FILE* f = fopen(argv[1], "r");
  if (!f) {
    perror(argv[1]);
    return 3;
  }
  int count = 0;
  struct Card* cards = 0;
  for (;;) {
    struct Card card;
    if (!(card.qa[0] = readline(f)))
      break;
    card.qa[0] = strdup(card.qa[0]);
    if (!(card.qa[1] = readline(f))) {
      fprintf(stderr, "%s: flash card file has odd number of lines\n", argv[1]);
      exit(1);
    }
    card.qa[1] = strdup(card.qa[1]);
    cards = xrealloc(cards, (count + 1) * sizeof(struct Card));
    cards[count++] = card;
  }
  fclose(f);

  // randomize
  srand(time(0));
  shuffle(cards, count);

  // catch ctrl-c
  struct sigaction sa;
  sa.sa_flags = 0;
  sa.sa_handler = onsig;
  sigemptyset(&sa.sa_mask);
  sigaction(SIGINT, &sa, 0);

  // enter raw mode
  struct termios ot;
  tcgetattr(1, &ot);
  struct termios nt = ot;
  cfmakeraw(&nt);
  nt.c_lflag |= ISIG;
  tcsetattr(1, TCSANOW, &nt);
  printf("\033[?25l");

  // tell terminals that support bidi (e.g. vte) we're handling it
  printf("\033[8l");

  // show flash cards
  int i = 0;
  while (!g_done) {
    show(cards[i / 2].qa[i % 2], i / 2, count);

    // press any key
    char b[8] = {0};
    read(0, b, sizeof(b));

    // q quits
    if (b[0] == 'q')
      break;

    // b or ctrl-b goes backward
    if (b[0] == 'b' ||  //
        b[0] == ('B' ^ 0100)) {
      if (--i < 0)
        i = count * 2 - 1;
      i &= -2;
      continue;
    }

    // p or ctrl-p goes backward
    if (b[0] == 'p' ||  //
        b[0] == ('P' ^ 0100)) {
      if (--i < 0)
        i = count * 2 - 1;
      i &= -2;
      continue;
    }

    // up arrow goes backward
    if (b[0] == 033 &&  //
        b[1] == '[' &&  //
        b[2] == 'A') {
      if (--i < 0)
        i = count * 2 - 1;
      i &= -2;
      continue;
    }

    // left arrow goes backward
    if (b[0] == 033 &&  //
        b[1] == '[' &&  //
        b[2] == 'D') {
      if (--i < 0)
        i = count * 2 - 1;
      i &= -2;
      continue;
    }

    // only advance
    if (++i == count * 2)
      i = 0;
  }

  // free memory
  for (int i = 0; i < count; ++i)
    for (int j = 0; j < 2; ++j)
      free(cards[i].qa[j]);
  free(cards);

  // cleanup terminal and show cursor
  tcsetattr(1, TCSANOW, &ot);
  printf("\033[8h");
  printf("\033[?25h");
  printf("\n");
}
