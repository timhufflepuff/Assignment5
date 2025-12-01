// WE WERE PARTNERS!!! 
// 1. Tim Hoefler (ID: 31152821)
// 2. Anna Hoefler (ID: 34163930)

/* 
 * tsh - A tiny shell program with job control
 * 
 * <Put your name and login ID here>
 */
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <string.h>
#include <ctype.h>
#include <signal.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <errno.h>

/* Misc manifest constants */
#define MAXLINE    1024   /* max line size */
#define MAXARGS     128   /* max args on a command line */
#define MAXJOBS      16   /* max jobs at any point in time */
#define MAXJID    1<<16   /* max job ID */

/* Job states */
#define UNDEF 0 /* undefined */
#define FG 1    /* running in foreground */
#define BG 2    /* running in background */
#define ST 3    /* stopped */

/* 
 * Jobs states: FG (foreground), BG (background), ST (stopped)
 * Job state transitions and enabling actions:
 *     FG -> ST  : ctrl-z
 *     ST -> FG  : fg command
 *     ST -> BG  : bg command
 *     BG -> FG  : fg command
 * At most 1 job can be in the FG state.
 */

/* Global variables */
extern char **environ;      /* defined in libc */
char prompt[] = "tsh> ";    /* command line prompt (DO NOT CHANGE) */
int verbose = 0;            /* if true, print additional output */
int nextjid = 1;            /* next job ID to allocate */
char sbuf[MAXLINE];         /* for composing sprintf messages */

struct job_t {              /* The job struct */
    pid_t pid;              /* job PID */
    int jid;                /* job ID [1, 2, ...] */
    int state;              /* UNDEF, BG, FG, or ST */
    char cmdline[MAXLINE];  /* command line */
};
struct job_t jobs[MAXJOBS]; /* The job list */

// Helper struct to hold command info including redirection
struct cmd_info {
    char* infile;    // Input redirection file
    char* outfile;    // Output redirection file
    char* errfile;    // Error redirection file
    int append;       // Append flag for output redirection
    int append_err;   // Append flag for error redirection
    char* cmd_argv[MAXARGS]; // Argument list for execve after removed redirection operators. "cleaned"
};
/* End global variables */


/* Function prototypes */

/* Here are the functions that you will implement */
void eval(char *cmdline);
int builtin_cmd(char **argv);
void do_bgfg(char **argv);
void waitfg(pid_t pid);

void sigchld_handler(int sig);
void sigtstp_handler(int sig);
void sigint_handler(int sig);

/* Here are helper routines that we've provided for you */
int parseline(const char *cmdline, char **argv); 
void sigquit_handler(int sig);

void clearjob(struct job_t *job);
void initjobs(struct job_t *jobs);
int maxjid(struct job_t *jobs); 
int addjob(struct job_t *jobs, pid_t pid, int state, char *cmdline);
int deletejob(struct job_t *jobs, pid_t pid); 
pid_t fgpid(struct job_t *jobs);
struct job_t *getjobpid(struct job_t *jobs, pid_t pid);
struct job_t *getjobjid(struct job_t *jobs, int jid); 
int pid2jid(pid_t pid); 
void listjobs(struct job_t *jobs);

void usage(void);
void unix_error(char *msg);
void app_error(char *msg);
typedef void handler_t(int);
handler_t *Signal(int signum, handler_t *handler);

/*
 * main - The shell's main routine 
 */
int main(int argc, char **argv) 
{
    int c;  // THE PROGRAM WON'T WORK ON LINUX WITHOUT DECLARING THIS AS AN INT (NOT A CHAR!!!!)
    char cmdline[MAXLINE];
    int emit_prompt = 1; /* emit prompt (default) */

    /* Redirect stderr to stdout (so that driver will get all output
     * on the pipe connected to stdout) */
    dup2(1, 2);

    /* Parse the command line */
    while ((c = getopt(argc, argv, "hvp")) != EOF) {
        switch (c) {
        case 'h':             /* print help message */
            usage();
	    break;
        case 'v':             /* emit additional diagnostic info */
            verbose = 1;
	    break;
        case 'p':             /* don't print a prompt */
            emit_prompt = 0;  /* handy for automatic testing */
	    break;
	default:
            usage();
	}
    }

    /* Install the signal handlers */

    /* These are the ones you will need to implement */
    Signal(SIGINT,  sigint_handler);   /* ctrl-c */
    Signal(SIGTSTP, sigtstp_handler);  /* ctrl-z */
    Signal(SIGCHLD, sigchld_handler);  /* Terminated or stopped child */

    /* This one provides a clean way to kill the shell */
    Signal(SIGQUIT, sigquit_handler); 

    /* Initialize the job list */
    initjobs(jobs);

    /* Execute the shell's read/eval loop */
    while (1) {

	/* Read command line */
	if (emit_prompt) {
	    printf("%s", prompt);
	    fflush(stdout);
	}
	if ((fgets(cmdline, MAXLINE, stdin) == NULL) && ferror(stdin))
	    app_error("fgets error");
	if (feof(stdin)) { /* End of file (ctrl-d) */
	    fflush(stdout);
	    exit(0);
	}

	/* Evaluate the command line */
	eval(cmdline);
	fflush(stdout);
	fflush(stdout);
    } 

    exit(0); /* control never reaches here */
}

/* 
 * parse_redir - Parse the command line of any redirect operatorsand build the cmd_info struct.
 * 
 * Args:
 *      argv: Argument list array (null terminated)
 *      cmd_info: Pointer to cmd_info struct to populate
 * 
 * Purpose: Extract redirection operators and filenames from argv array, and populate cmd_info struct
 * Returns: 0 on success, -1 on failure
 */
int parse_redir(char **argv, struct cmd_info *cmd_info) {
    // Initilize cmd_info struct fields
    cmd_info->infile = NULL;   // Input redirection file
    cmd_info->outfile = NULL;  // Output redirection file
    cmd_info->errfile = NULL;  // Error redirection file
    cmd_info->append = 0;      // Append flag for output redirection
    cmd_info->append_err = 0;  // Append flag for error redirection
    int i, j = 0;

    for (i = 0; argv[i] != NULL; i++){

        if (!strcmp(argv[i], "<")){ // Input redirection
            // Protect against missing filename
            if (argv[i+1] == NULL){
                printf("Redirection operator %s missing filename\n", argv[i]);
                return -1;
            }
            cmd_info->infile = argv[i+1];     // argv i+1 is/should be the filename
            cmd_info->append = 0;             // Clear append flag
            i++;                              // Skip next argument since it's the filename
        }
        else if (!strcmp(argv[i], ">") || !strcmp(argv[i], ">>")){ // Output redirection
            // Protect against missing filename
            if (argv[i+1] == NULL){
                printf("Redirection operator %s missing filename\n", argv[i]);
                return -1;
            }
            cmd_info->outfile = argv[i+1];             // argv i+1 is/should be the filename
            cmd_info->append = !strcmp(argv[i], ">>"); // Will set append flag = 1 if operator is >>, zero otherwise
            i++;                                       // Skip next argument since it's the filename
        }
        else if (!strcmp(argv[i], "2>") || !strcmp(argv[i], "2>>")){ // Error redirection
            // Protect against missing filename
            if (argv[i+1] == NULL){
                printf("Redirection operator %s missing filename\n", argv[i]);
                return -1;
            }
            cmd_info->errfile = argv[i+1];                  // argv i+1 is/should be the filename
            cmd_info->append_err = !strcmp(argv[i], "2>>"); // Will set append_err flag = 1 if operator is 2>>, zero otherwise
            i++;                                            // Skip next argument since it's the filename
        }
        else{ 
            cmd_info->cmd_argv[j++] = argv[i]; // If NOT a redirection operator, copy to cmd_argv
        }

    }

    cmd_info->cmd_argv[j] = NULL;          // Null terminate cmd_argv
    if (cmd_info->cmd_argv[0] == NULL){   // No command to execute after parsing (error check)
        printf("Syntax Error: No commands specified\n");
        return -1;
    }

    return 0;
}

/* 
 * run_pipes - Execute a pipeline of commands with possible redirections
 * Args:
 *  pipeline: array of cmd_info structs for each command
 *  num_cmds: number of commands in the pipeline
 * 
 * Returns: 0 on success, -1 on failure
 */
int run_pipes(struct cmd_info *pipeline, int num_cmds){
    // TO BE IMPLEMENTED LATER IF WE HAVE TIME
    int pipes[MAXJOBS - 1][2]; // Array to hold pipe file descriptors
    pid_t pids[MAXJOBS];       // Array to hold child PIDs

    // Create the needed pipes (num_cmds - 1 pipes for num_cmds commands)
    for (int i = 0; i < num_cmds - 1; i++){
        // Creates pipe and stores file descriptors in pipes[i]
        if (pipe(pipes[i]) < 0){
            unix_error("Pipe creation error");
        }
    }

    for (int j = 0; j < num_cmds; j++){
        pid_t pid = fork();

        if (pid < 0){
            unix_error("Fork error");
        }
        if (!pid){ // Child Process starts here
            if (j > 0 && pipeline[j].infile == NULL){
                // If not the first command, redirect stdin to read end of previous pipe
                if (dup2(pipes[j - 1][0], STDIN_FILENO) < 0){
                    unix_error("dup2 error for stdin in pipe");
                }
            }
            if (j < num_cmds - 1 && pipeline[j].outfile == NULL){
                // Not the last command, redirect stdout to write end of current pipe
                if (dup2(pipes[j][1], STDOUT_FILENO) < 0){
                    unix_error("dup2 error for stdout in pipe");
                }
            }

            // ===== Support for any redirections specified for this command ======
            // Support for input redirection
            if (pipeline[j].infile != NULL){
                // Open input file for reading
                FILE* in_fd = fopen(pipeline[j].infile, "r");
                if (in_fd == NULL){
                    unix_error("Input file open error");
                }
                // Redirect stdin to infile
                if (dup2(fileno(in_fd), STDIN_FILENO) < 0) {
                    // Error should never happen... but added for robustness
                    unix_error("dup2 error for input file");
                }

                fclose(in_fd); // Close original file descriptor
            }

            // Support for output redirection
            if (pipeline[j].outfile != NULL){
                // Open output file for writing (append or write)
                FILE* out_fd;
                if (pipeline[j].append){
                    out_fd = fopen(pipeline[j].outfile, "a"); // Append mode
                }
                else{
                    out_fd = fopen(pipeline[j].outfile, "w"); // write mode
                }
                if (out_fd == NULL){
                    // Robust error detection
                    unix_error("Output file open error");
                }

                // Redirect stdout to outfile
                if (dup2(fileno(out_fd), STDOUT_FILENO) < 0){
                    // Error should never happen... but added for robustness
                    unix_error("dup2 error for output file");
                }
                fclose(out_fd); // Close original file descriptor
            }

            // Support for error redirection
            if (pipeline[j].errfile != NULL){
                // Open error file for writing (append or write)
                FILE* err_fd;
                if (pipeline[j].append_err){
                    err_fd = fopen(pipeline[j].errfile, "a"); // Append mode
                }
                else{
                    err_fd = fopen(pipeline[j].errfile, "w"); // write mode
                }

                if (err_fd == NULL){
                    // Robut error detection
                    unix_error("Error file open error");
                }

                // Redirect stderr to errfile
                if (dup2(fileno(err_fd), STDERR_FILENO) < 0) {
                    // Error should never happen... but added for robustness
                    unix_error("dup2 error for error file");
                }
                fclose(err_fd); // Close original file descriptor
            }


            // Close all pipe fds in child
            for (int k = 0; k < num_cmds - 1; k++){
                close(pipes[k][0]);
                close(pipes[k][1]);
            }

            // Execute command
            int execve_err = execve(pipeline[j].cmd_argv[0], pipeline[j].cmd_argv, environ);
            if (execve_err < 0){
                printf("%s: Command not found.\n", pipeline[j].cmd_argv[0]);
                exit(0);
            }
        }
        else{
            // Parent process - save child PIDs
            pids[j] = pid;      
        }
    }

    for (int z = 0; z < num_cmds - 1; z++){
        // Close all pipe fds in parent so children can see EOF
        close(pipes[z][0]);
        close(pipes[z][1]);
    
    }

    for (int j = 0; j < num_cmds; j++){
        // Wait for all child processes to finish
        int status;
        if (waitpid(pids[j], &status, 0) < 0 && (errno != ECHILD)){
            unix_error("waitpid error");
        };

    }

    return 0;
}

/* 
 * eval - Evaluate the command line that the user has just typed in
 * 
 * If the user has requested a built-in command (quit, jobs, bg or fg)
 * then execute it immediately. Otherwise, fork a child process and
 * run the job in the context of the child. If the job is running in
 * the foreground, wait for it to terminate and then return.  Note:
 * each child process must have a unique process group ID so that our
 * background children don't receive SIGINT (SIGTSTP) from the kernel
 * when we type ctrl-c (ctrl-z) at the keyboard.  
*/
void eval(char *cmdline){
    char* argv[MAXARGS];               // Argument list prior to parsing redirection operators
    int num_cmds = 0;                  // Number of commands in pipeline
    //struct cmd_info ci;              // Create cmd_info struct to hold redirection info
    struct cmd_info pipeline[MAXJOBS]; // For multiple commands (pipes)


    int bg  = parseline(cmdline, argv); // Parses line into argv array and returns if background job
    
    if (argv[0] == NULL){ // Ignore empty lines
        return;    
    }

    // Run Built-in commands immediately
    if (builtin_cmd(argv)){
        return;
    }

    // ======================== Scan for Pipes & Redirection Operators ================================
    int num_pipes = 0; // Number of pipes detected
    for (int k = 0; argv[k] != NULL; k++){
        if (!strcmp(argv[k], "|")){
            num_pipes++;
        }
    }

    // Simple case of no pipes
    if (num_pipes == 0 ){
        if (parse_redir(argv, &pipeline[0]) < 0) {
            return;   // Error parsing redirection
        }
        num_cmds = 1; // Only one command to run
    }
    // More complex case of pipes... or MANY pipes! 
    else{
        char* cmdv[MAXJOBS][MAXARGS]; // Array to hold individual command argv arrays
        int cmd_argc[MAXJOBS];        // Count of arguments for each command
        int i = 0;                    // Index for argv array
        num_cmds = 0;

        // Protect against indexing past end of argv
        while (argv[i] != NULL){
            int j = 0;                // Index for cmdv[num_cmds]

            // Extract commands, arg by arg, until pipe or end of argv array
            while (argv[i] != NULL && (strcmp(argv[i], "|") != 0)){
                cmdv[num_cmds][j++] = argv[i++]; // Copy argument to 'current' working command
            }
            cmdv[num_cmds][j] = NULL; // Null terminate each command 
            cmd_argc[num_cmds] = j;   // Save # of arguments for this command
            num_cmds++;

            // Check if argv is null to avoid overrunning array (needed due to inner loop incrementing "i")
            if (argv[i] == NULL){
                break;
            }
            i++; // Skip over pipe symbol to move onto next command
        }

        // Parse redirection operators for each command in pipeline
        for (int k = 0; k < num_cmds; k++){
            // cmdv[k] is multiple smaller "argv arrays" correlating to command number k
            //pipeline[k] is cmd_info struct for command number k (with any redirection info)
            if (parse_redir(cmdv[k], &pipeline[k]) < 0) {
                return;   // Error in redirection parsing for any of the separated commands
            }
        }

        run_pipes(pipeline, num_cmds);
        return;
    }


    
    
    // Block sigchld interrupt signals before forking
    sigset_t mask, prev_mask;
    sigemptyset(&mask);         // Clear the mask first
    sigaddset(&mask, SIGCHLD);  // Child status change
    if (sigprocmask(SIG_BLOCK, &mask, &prev_mask) < 0) {
        unix_error("sigprocmask error");
    }

    pid_t chld_pid = fork();   // Create fork and save child pid
    if (chld_pid < 0){         // Fork error (should never happen but... robustness!)
        unix_error("Fork error");
    }
    if (!chld_pid){            // IF we are the child... (child's pid == 0)
        if (setpgid(0,0) < 0) {
            unix_error("setpgid error");
        }
        if (sigprocmask(SIG_SETMASK, &prev_mask, NULL) < 0) {
            unix_error("sigprocmask error");
        }

        // Handle I/O Redirection below (if necesaary):
        if (pipeline[0].infile != NULL){
            // Open input file for reading
            FILE* in_fd = fopen(pipeline[0].infile, "r");
            if (in_fd == NULL){
                unix_error("Input file open error");
            }
            // Redirect stdin to infile
            if (dup2(fileno(in_fd), STDIN_FILENO) < 0) {
                // Error should never happen... but added for robustness
                unix_error("dup2 error for input file");
            }

            fclose(in_fd); // Close original file descriptor
        }

        if (pipeline[0].outfile != NULL){
            // Open output file for writing (append or write)
            FILE* out_fd;
            if (pipeline[0].append){
                out_fd = fopen(pipeline[0].outfile, "a"); // Append mode
            }
            else{
                out_fd = fopen(pipeline[0].outfile, "w"); // write mode
            }

            if (out_fd == NULL){
                // Robust error detection
                unix_error("Output file open error");
            }
            // Redirect stdout to outfile
            if (dup2(fileno(out_fd), STDOUT_FILENO) < 0){
                // Error should never happen... but added for robustness
                unix_error("dup2 error for output file");
            }

            fclose(out_fd); // Close original file descriptor
        }

        if (pipeline[0].errfile != NULL){
            // Open error file for writing (append or write)
            FILE* err_fd;
            if (pipeline[0].append_err){
                err_fd = fopen(pipeline[0].errfile, "a"); // Append mode
            }
            else{
                err_fd = fopen(pipeline[0].errfile, "w"); // write mode
            }

            if (err_fd == NULL){
                // Robut error detection
                unix_error("Error file open error");
            }
            // Redirect stderr to errfile
            if (dup2(fileno(err_fd), STDERR_FILENO) < 0) {
                // Error should never happen... but added for robustness
                unix_error("dup2 error for error file");
            }
            fclose(err_fd); // Close original file descriptor
        }

        // Try and Execute the command (save return value):
        int execve_err = execve(pipeline[0].cmd_argv[0], pipeline[0].cmd_argv, environ); 

        //If command was not able to execute, exit child process:
        if (execve_err < 0){
            printf("%s: Command not found.\n", pipeline[0].cmd_argv[0]);
            exit(0);
        }
    }

    
    if (bg){
        // Add background job, then restore mask and print job line
        addjob(jobs, chld_pid, BG, cmdline);
        if (sigprocmask(SIG_SETMASK, &prev_mask, NULL) < 0) {
            unix_error("sigprocmask error");
        }

        printf("[%d] (%d) %s", pid2jid(chld_pid), chld_pid, cmdline);
    } 
    else{
        // Add to foreground if NOT a background task and restoring mask for parent
        addjob(jobs, chld_pid, FG, cmdline);
        if (sigprocmask(SIG_SETMASK, &prev_mask, NULL) < 0) {
            unix_error("sigprocmask error");
        }
        waitfg(chld_pid);
    }

    return;
}

/* 
 * parseline - Parse the command line and build the argv array.
 * 
 * Characters enclosed in single quotes are treated as a single
 * argument.  Return true if the user has requested a BG job, false if
 * the user has requested a FG job.  
 */
int parseline(const char *cmdline, char **argv) 
{
    static char array[MAXLINE]; /* holds local copy of command line */
    char *buf = array;          /* ptr that traverses command line */
    char *delim;                /* points to first space delimiter */
    int argc;                   /* number of args */
    int bg;                     /* background job? */

    strcpy(buf, cmdline);
    buf[strlen(buf)-1] = ' ';  /* replace trailing '\n' with space */
    while (*buf && (*buf == ' ')){  /* ignore leading spaces */
        buf++;
    }

    /* Build the argv list */
    argc = 0;
    if (*buf == '\'') { //If argument starts with apostrophe
	    buf++;          //Move past the opening apostrophe
	    delim = strchr(buf, '\''); //Pointer to closing apostrophe (sets end of argument)
    }
    else {
	    delim = strchr(buf, ' ');  //Pointer to first space sets end of argument
    }

    while (delim) {
	    argv[argc++] = buf;  //Set pointer to the start of argument in argv array
	    *delim = '\0';       //Terminate argument with null terminator (effectively making a string)
	    buf = delim + 1;
	    while (*buf && (*buf == ' ')) buf++; /* ignore leading spaces */

	    if (*buf == '\'') {
	        buf++; 
	        delim = strchr(buf, '\'');
	    }
	    else {
	        delim = strchr(buf, ' ');
	    }
    }
    argv[argc] = NULL;
    
    if (argc == 0)  /* ignore blank line */
	    return 1;

    /* should the job run in the background? */
    if ((bg = (*argv[argc-1] == '&')) != 0) {
	argv[--argc] = NULL;
    }
    return bg;
}

/* 
 * builtin_cmd - If the user has typed a built-in command then execute
 *    it immediately.  
 */
int builtin_cmd(char **argv) {
    if (argv[0] == NULL) {
        return 1;
    }
    if (!strcmp(argv[0], "quit")) {
        exit(0);
    }
    if (!strcmp(argv[0], "jobs")) {
        listjobs(jobs);
        return 1;
    }
    if (!strcmp(argv[0], "bg") || !strcmp(argv[0], "fg")) {
        do_bgfg(argv);
        return 1;
    }
    if (!strcmp(argv[0], "&")) {
        return 1;
    }
    return 0;     /* not a builtin command */
}

/* 
 * do_bgfg - Execute the builtin bg and fg commands
 */
void do_bgfg(char **argv) {
    if (argv[1] == NULL) {
        if (!strcmp(argv[0], "bg")) {
            printf("bg command requires PID or %%jobid\n");
        } else {
            printf("fg command requires PID or %%jobid\n");
        }
        return;
    }

    struct job_t *job = NULL;
    pid_t pid = 0;
    int jid = 0;

    if (argv[1][0] == '%') {
        /* Job ID */
        if (sscanf(argv[1]+1, "%d", &jid) != 1) {
            if (!strcmp(argv[0], "bg")) {
                printf("bg: argument must be a PID or %%jobid\n");
            } else {
                printf("fg: argument must be a PID or %%jobid\n");
            }
            return;
        }
        job = getjobjid(jobs, jid);
        if (job == NULL) {
            printf("%%%d: no such job\n", jid);
            return;
        }
        pid = job->pid;

    } else if (isdigit((unsigned char)argv[1][0])) {
        /* PID */
        if (sscanf(argv[1], "%d", &pid) != 1) {
            if (!strcmp(argv[0], "bg")) {
                printf("bg: argument must be a PID or %%jobid\n");
            } else {
                printf("fg: argument must be a PID or %%jobid\n");
            }
            return;
        }
        job = getjobpid(jobs, pid);
        if (job == NULL) {
            printf("(%d): no such process\n", pid);
            return;
        }
    } else {
        if (!strcmp(argv[0], "bg")) {
            printf("bg: argument must be a PID or %%jobid\n");
        } else {
            printf("fg: argument must be a PID or %%jobid\n");
        }
        return;
    }

    if (kill(-job->pid, SIGCONT) < 0) {
        unix_error("kill (SIGCONT) error");
    }

    if(!strcmp(argv[0], "bg")) {
        job->state = BG;
        printf("[%d] (%d) %s", job->jid, job->pid, job->cmdline);
    } else {
        job->state = FG;
        waitfg(job->pid);
    }
}


/* 
 * waitfg - Block until process pid is no longer the foreground process
 */
void waitfg(pid_t pid)
{
    //While pid is a foreground job, keep looping. If pid doesn't exist it just returns anyways
    while(pid == fgpid(jobs)){
        sleep(1);
    } 
    return;
}

/*****************
 * Signal handlers
 *****************/

/* 
 * sigchld_handler - The kernel sends a SIGCHLD to the shell whenever
 *     a child job terminates (becomes a zombie), or stops because it
 *     received a SIGSTOP or SIGTSTP signal. The handler reaps all
 *     available zombie children, but doesn't wait for any other
 *     currently running children to terminate.  
 */
void sigchld_handler(int sig) 
{
    int old_errno = errno;
    int status;
    pid_t pid;

    while (1){
        pid = waitpid(-1, &status, WNOHANG | WUNTRACED);

        if (pid > 0){
            struct job_t *job = getjobpid(jobs, pid);
            // Probably would not happen but just in case
            if (job == NULL){ continue; } 
        
            if (WIFSTOPPED(status)){
                //Child stopped - Mark as ST and report
                job->state = ST;
                printf("Job [%d] (%d) stopped by signal %d\n", job->jid, job->pid, WSTOPSIG(status));
            }
            else if (WIFSIGNALED(status)){
                // Child terminated due to uncaught signal
                printf("Job [%d] (%d) terminated by signal %d\n", job->jid, job->pid, WTERMSIG(status));
                deletejob(jobs, pid);
            }
            else if (WIFEXITED(status)){
                // Child exited normally. No need for message
                deletejob(jobs, pid);
            }
            
        }
        // No more children have state changes to report now
        else if (pid == 0){
            break;
        }
        else{ // PID < 0
            if (errno == ECHILD){
                // No Children to reap.
                break;
            }
        }
    }

    errno = old_errno;
    return;
}

/* 
 * sigint_handler - The kernel sends a SIGINT to the shell whenver the
 *    user types ctrl-c at the keyboard.  Catch it and send it along
 *    to the foreground job.  
 */
void sigint_handler(int sig) 
{
    int old_errno = errno;   // Save original errno so handler doesn't garble it up
    pid_t pid = fgpid(jobs); // Get foreground PID
    if (pid != 0){
        // Send SIGINT to entire foreground process group
        if (kill(-pid, SIGINT) < 0 && errno != ESRCH){
            unix_error("Kill (SIGINT) error");
        }

    }
    errno = old_errno; //Restore Original errno
    return;
}

/*
 * sigtstp_handler - The kernel sends a SIGTSTP to the shell whenever
 *     the user types ctrl-z at the keyboard. Catch it and suspend the
 *     foreground job by sending it a SIGTSTP.  
 */
void sigtstp_handler(int sig) 
{
    int old_errno = errno;    // Save orignal errno
    pid_t pid = fgpid(jobs);  // Get foreground PID
    if (pid != 0){
        // Send SIGTSTP to entire process group
        if (kill(-pid, SIGTSTP) < 0 && errno != ESRCH){
            unix_error("Kill (SIGTSTP) error");
        }
    }
    errno = old_errno; // Restore original errno
    return;
}

/*********************
 * End signal handlers
 *********************/

/***********************************************
 * Helper routines that manipulate the job list
 **********************************************/

/* clearjob - Clear the entries in a job struct */
void clearjob(struct job_t *job) {
    job->pid = 0;
    job->jid = 0;
    job->state = UNDEF;
    job->cmdline[0] = '\0';
}

/* initjobs - Initialize the job list */
void initjobs(struct job_t *jobs) {
    int i;

    for (i = 0; i < MAXJOBS; i++)
	clearjob(&jobs[i]);
}

/* maxjid - Returns largest allocated job ID */
int maxjid(struct job_t *jobs) 
{
    int i, max=0;

    for (i = 0; i < MAXJOBS; i++)
	if (jobs[i].jid > max)
	    max = jobs[i].jid;
    return max;
}

/* addjob - Add a job to the job list */
int addjob(struct job_t *jobs, pid_t pid, int state, char *cmdline) 
{
    int i;
    
    if (pid < 1)
	return 0;

    for (i = 0; i < MAXJOBS; i++) {
	if (jobs[i].pid == 0) {
	    jobs[i].pid = pid;
	    jobs[i].state = state;
	    jobs[i].jid = nextjid++;
	    if (nextjid > MAXJOBS)
		nextjid = 1;
	    strcpy(jobs[i].cmdline, cmdline);
  	    if(verbose){
	        printf("Added job [%d] %d %s\n", jobs[i].jid, jobs[i].pid, jobs[i].cmdline);
            }
            return 1;
	}
    }
    printf("Tried to create too many jobs\n");
    return 0;
}

/* deletejob - Delete a job whose PID=pid from the job list */
int deletejob(struct job_t *jobs, pid_t pid) 
{
    int i;

    if (pid < 1)
	return 0;

    for (i = 0; i < MAXJOBS; i++) {
	if (jobs[i].pid == pid) {
	    clearjob(&jobs[i]);
	    nextjid = maxjid(jobs)+1;
	    return 1;
	}
    }
    return 0;
}

/* fgpid - Return PID of current foreground job, 0 if no such job */
pid_t fgpid(struct job_t *jobs) {
    int i;

    for (i = 0; i < MAXJOBS; i++)
	if (jobs[i].state == FG)
	    return jobs[i].pid;
    return 0;
}

/* getjobpid  - Find a job (by PID) on the job list */
struct job_t *getjobpid(struct job_t *jobs, pid_t pid) {
    int i;

    if (pid < 1)
	return NULL;
    for (i = 0; i < MAXJOBS; i++)
	if (jobs[i].pid == pid)
	    return &jobs[i];
    return NULL;
}

/* getjobjid  - Find a job (by JID) on the job list */
struct job_t *getjobjid(struct job_t *jobs, int jid) 
{
    int i;

    if (jid < 1)
	return NULL;
    for (i = 0; i < MAXJOBS; i++)
	if (jobs[i].jid == jid)
	    return &jobs[i];
    return NULL;
}

/* pid2jid - Map process ID to job ID */
int pid2jid(pid_t pid) 
{
    int i;

    if (pid < 1)
	return 0;
    for (i = 0; i < MAXJOBS; i++)
	if (jobs[i].pid == pid) {
            return jobs[i].jid;
        }
    return 0;
}

/* listjobs - Print the job list */
void listjobs(struct job_t *jobs) 
{
    int i;
    
    for (i = 0; i < MAXJOBS; i++) {
	if (jobs[i].pid != 0) {
	    printf("[%d] (%d) ", jobs[i].jid, jobs[i].pid);
	    switch (jobs[i].state) {
		case BG: 
		    printf("Running ");
		    break;
		case FG: 
		    printf("Foreground ");
		    break;
		case ST: 
		    printf("Stopped ");
		    break;
	    default:
		    printf("listjobs: Internal error: job[%d].state=%d ", 
			   i, jobs[i].state);
	    }
	    printf("%s", jobs[i].cmdline);
	}
    }
}
/******************************
 * end job list helper routines
 ******************************/


/***********************
 * Other helper routines
 ***********************/

/*
 * usage - print a help message
 */
void usage(void) 
{
    printf("Usage: shell [-hvp]\n");
    printf("   -h   print this message\n");
    printf("   -v   print additional diagnostic information\n");
    printf("   -p   do not emit a command prompt\n");
    exit(1);
}

/*
 * unix_error - unix-style error routine
 */
void unix_error(char *msg)
{
    fprintf(stdout, "%s: %s\n", msg, strerror(errno));
    exit(1);
}

/*
 * app_error - application-style error routine
 */
void app_error(char *msg)
{
    fprintf(stdout, "%s\n", msg);
    exit(1);
}

/*
 * Signal - wrapper for the sigaction function
 */
handler_t *Signal(int signum, handler_t *handler) 
{
    struct sigaction action, old_action;

    action.sa_handler = handler;  
    sigemptyset(&action.sa_mask); /* block sigs of type being handled */
    action.sa_flags = SA_RESTART; /* restart syscalls if possible */

    if (sigaction(signum, &action, &old_action) < 0)
	unix_error("Signal error");
    return (old_action.sa_handler);
}

/*
 * sigquit_handler - The driver program can gracefully terminate the
 *    child shell by sending it a SIGQUIT signal.
 */
void sigquit_handler(int sig) 
{
    printf("Terminating after receipt of SIGQUIT signal\n");
    exit(1);
}



