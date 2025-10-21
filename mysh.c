#include <stdio.h>
#include <stdbool.h>
#include <malloc.h>
#include <unistd.h>    // fork()
#include <stdlib.h>    // exit()
#include <inttypes.h>  // intmax_t
#include <sys/wait.h>  // wait()
#include <string.h>    // strcspn(), strtok
#include <errno.h>     // ECHILD
#include <fcntl.h>     // O_RDONLY, open

#include "tokens.h"

#include "util.h"

#include "lex.c"

/* Parser lookahead */
token_t lookahead;

/* The lookahead's lexeme */
char *lexeme;

/* Consume one token from the lexer. */
void consume();

/* Command-line parser. */
void parse();

/* Command interpreter. */
void run_commands();

void consume() {
  lookahead = yylex();
  lexeme = copystr(yytext);
}

int main(int argc, char **argv) {
  parse();
  run_commands();
}

void parse() {
  // Consumes (reads first token)
  consume();

  // Allows for a blank line
  if (lookahead == END_OF_LINE){
    consume();
    return;
  }

  // Creates a new command node 
  command_t *C1 = add_command();
  int i = 0;

  // The first token must be a name or arg
  ensure(lookahead, STRING);
  while (match(lookahead, STRING)){
    // Checks the limits for aarguments then exit if fails
      if (i >= MAX_ARGS - 1) {
	fprintf(stderr, "Too many args (MAX_ARGS=%d)\n", MAX_ARGS);
	exit(EXIT_FAILURE);
      }

      // Saves the lexeme(argument) into argv
      C1->argv[i++] = lexeme;
      // Keep the null terminate
      C1->argv[i] = NULL;
      consume();
  }
  
  // These are the optional redirects in order 
  if (match(lookahead, REDIRECT_IN)) {
    consume();
    ensure(lookahead, STRING);
    // Stores the name of file
    C1->in = lexeme;
    consume();
  }

  // Arguments list                                                                              
  if (match(lookahead, REDIRECT_OUT)) {
    consume();
    ensure(lookahead, STRING);
    // Stores ouput filename
    C1->out = lexeme;
    consume();
  }

  // How it will handle optional pipes
  if (match(lookahead, PIPE)) {
    consume();

    command_t *C2 = add_command();
    int j = 0;

    // Parse the second command
    ensure(lookahead, STRING);
    while (match(lookahead, STRING)) {
      if (j >= MAX_ARGS - 1) {
	fprintf(stderr, "Too many args (MAX_ARGS=%d)\n", MAX_ARGS);
	exit(EXIT_FAILURE);
      }
      C2->argv[j++] = lexeme;
      C2->argv[j] = NULL;
      consume();
    }
  
    // Optional redirects for the second command
    if (match(lookahead, REDIRECT_IN)) {
      consume();
      ensure(lookahead, STRING);
      C2->in = lexeme;
      consume();
    }
  
    if (match(lookahead, REDIRECT_OUT)) {
      consume();
      ensure(lookahead, STRING);
      C2->out = lexeme;
      consume();
    }

    // This supports only one pipe error otherwise
    if (match(lookahead, PIPE)) {
      fprintf(stderr, "error\n");
      exit(EXIT_FAILURE);
    }
  }

  // Ensure line ends properly
  ensure(lookahead, END_OF_LINE);
  return;
}

void run_commands() {
  // If there is not comand just return
  if (first_command == NULL) {
    return;
  }

  command_t *C1 = first_command;
  command_t *C2 = C1->next;


  // First case which is a single command with no pipe
  if (C2 == NULL) {
    pid_t pid = fork();
    
    // Error checker to see if fork failed
    if (pid < 0) {
      perror("fork");
      exit(EXIT_FAILURE);
    }
 
    if (pid == 0) {
      // Child begins the process for fork
      if (C1->in) {
        int fd = open(C1->in, O_RDONLY);
        if (fd < 0) {
	  perror("open <");
	  _exit(EXIT_FAILURE);
	}
        if (dup2(fd, STDIN_FILENO) < 0) {
	  perror("dup2 <");
	  _exit(EXIT_FAILURE);
	}
        close(fd);
      }

      // Handles the output redirection
      if (C1->out) {
        int fd = open(C1->out, O_WRONLY | O_CREAT | O_TRUNC, 0644);
        if (fd < 0) {
	  perror("open >");
	  _exit(EXIT_FAILURE);
	}
        if (dup2(fd, STDOUT_FILENO) < 0) {
	  perror("dup2 >");
	  _exit(EXIT_FAILURE);
	}
        close(fd);
      }

      // Executes the program using execvp
      execvp(C1->argv[0], C1->argv);
      perror("execv");
      _exit(EXIT_FAILURE);
    }

    // Parent waits for child
    if (wait(NULL) == -1) {
      perror("wait");
      exit(EXIT_FAILURE);
    }
    return;
  }

  // This is the second case so two commands 
  int pipefd[2];
  if (pipe(pipefd) == -1) {
    perror("pipe");
    exit(EXIT_FAILURE);
  }

  // Left side of the pipe is being created by fork
  pid_t lpid = fork();
  if (lpid < 0) {
    perror("fork");
    exit(EXIT_FAILURE);
  }

  if (lpid == 0) {
    // Left child writes
    if (close(pipefd[0]) == -1) {
      perror("close");
      _exit(EXIT_FAILURE);
    }

    // Redirects input if < is given
    if (C1->in) {
      int fd = open(C1->in, O_RDONLY);
      if (fd < 0) {
	perror("open <");
	_exit(EXIT_FAILURE);
      }
      if (dup2(fd, STDIN_FILENO) < 0) {
	perror("dup2 <");
	_exit(EXIT_FAILURE);
      }
      close(fd);
    }

    // sends STDOUT to write pipe
    if (dup2(pipefd[1], STDOUT_FILENO) == -1) {
      perror("dup2 pipe write");
      _exit(EXIT_FAILURE);
    }
    
    if (close(pipefd[1]) == -1) {
      perror("close");
      _exit(EXIT_FAILURE); }

    execvp(C1->argv[0], C1->argv);          
    perror("execvp");
    _exit(EXIT_FAILURE);
  }

  // Right side of pipe is created with fork
  pid_t rpid = fork();
  if (rpid < 0) {
    perror("fork");
    exit(EXIT_FAILURE);
  }

  if (rpid == 0) {
    // Right child reads from the pipe
    if (close(pipefd[1]) == -1) {
      perror("close");
      _exit(EXIT_FAILURE);
    }
    if (dup2(pipefd[0], STDIN_FILENO) == -1) {
	perror("dup2 pipe read");
	_exit(EXIT_FAILURE);
    }
    if (close(pipefd[0]) == -1) {
      perror("close");
      _exit(EXIT_FAILURE);
    }

    // Redirects output if > is given
    if (C2->out) {                           
      int fd = open(C2->out, O_WRONLY | O_CREAT | O_TRUNC, 0644);
      if (fd < 0) {
	perror("open >");
	_exit(EXIT_FAILURE);
      }
      if (dup2(fd, STDOUT_FILENO) < 0) {
	perror("dup2 >"); 
	_exit(EXIT_FAILURE);
      }
      close(fd);
    }

    execvp(C2->argv[0], C2->argv);
    perror("execvp");
    _exit(EXIT_FAILURE);
  }

  // Parent close both ends and wait for all children
  close(pipefd[0]);
  close(pipefd[1]);

  if (wait(NULL) == -1) {
    perror("wait");
    exit(EXIT_FAILURE);
  }
  if (wait(NULL) == -1) {
    perror("wait");
    exit(EXIT_FAILURE);
  }
  return;
}

  
