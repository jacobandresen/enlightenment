#include "e_system.h"

// ioprio_set() - dont need
//#include <linux/ioprio.h>

typedef enum
{
  SET,
  ADJ
} Mode;

static Eina_Bool
_pid_owned_by_caller(int pid)
{
  char buf[64];
  struct stat st;

  if (pid <= 0) return EINA_FALSE;
  snprintf(buf, sizeof(buf), "/proc/%i/stat", pid);
  if (stat(buf, &st) != 0) return EINA_FALSE;
  return st.st_uid == uid;
}

static Eina_Bool
_parse_proc_stat(FILE *f, int *pid_out, int *ppid_out)
{
  char line[4096], *rparen;
  int pid2 = -1, ppid = -1;

  if (!fgets(line, sizeof(line), f)) return EINA_FALSE;
  rparen = strrchr(line, ')');
  if (!rparen) return EINA_FALSE;
  if (sscanf(line, "%i ", &pid2) != 1) return EINA_FALSE;
  if (sscanf(rparen + 1, " %*c %i", &ppid) != 1) return EINA_FALSE;
  *pid_out = pid2;
  *ppid_out = ppid;
  return EINA_TRUE;
}

static void
_pri_adj_depth(int pid, int pri, Mode mode, int depth)
{
  Eina_List *files;
  char *file, buf[PATH_MAX];
  int pid2, ppid, oldpri, newpri = 0;
  FILE *f;
  int fd;
  struct stat st;

  if (depth > 64) return;
  if (!_pid_owned_by_caller(pid)) return;
  errno = 0;
  oldpri = getpriority(PRIO_PROCESS, pid);
  if ((oldpri == -1) && errno) return;
  if (pri > 40) pri = 40;
  else if (pri < -40) pri = -40;
  if      (mode == SET)  newpri = pri;
  else if (mode == ADJ)  newpri = oldpri + pri;
  if      (newpri >  19) newpri =  19; // lowest pri
  else if (newpri < -20) newpri = -20; // highest pri
  setpriority(PRIO_PROCESS, pid, newpri);
// shouldn't need to do this as default ionice class is "none" (0), and
// this inherits io priority FROM nice level
//  ioprio_set(IOPRIO_WHO_PROCESS, pid,
//             IOPRIO_PRIO_VALUE(2, 5));
  files = ecore_file_ls("/proc");
  EINA_LIST_FREE(files, file)
    {
      if (isdigit((unsigned char)file[0]))
        {
          snprintf(buf, sizeof(buf), "/proc/%s/stat", file);
          fd = open(buf, O_RDONLY);
          if (fd >= 0)
            {
              if (fstat(fd, &st) == 0)
                {
                  if (st.st_uid == uid)
                    {
                      f = fdopen(fd, "r");
                      if (f)
                        {
                          fd = -1;
                          pid2 = ppid = -1;
                          if (_parse_proc_stat(f, &pid2, &ppid) &&
                              (ppid == pid) && (pid2 > 0) && (pid2 != pid))
                            {
                              fclose(f);
                              f = NULL;
                              _pri_adj_depth(pid2, pri, mode, depth + 1);
                            }
                          if (f) fclose(f);
                        }
                    }
                }
            }
          if (fd >= 0) close(fd);
        }
      free(file);
    }
}

static void
_pri_adj(int pid, int pri, Mode mode)
{
  _pri_adj_depth(pid, pri, mode, 0);
}
static void
_cb_nice_set(void *data EINA_UNUSED, const char *params)
{
  // PID set|adj NICE_VAL_OR_ADJUST
  char buf[64] = "";
  int pid = -1, adj = 0;

  if (!params) return;
  if (sscanf(params, "%i %63s %i", &pid, buf, &adj) != 3) return;
  if (pid <= 0) return;
  if      (!strcmp(buf, "set")) _pri_adj(pid, adj, SET);
  else if (!strcmp(buf, "adj")) _pri_adj(pid, adj, ADJ);
}

void
e_system_nice_init(void)
{
  e_system_inout_command_register("nice-set", _cb_nice_set, NULL);
}

void
e_system_nice_shutdown(void)
{
   // only shutdown things we really have to - no need to free mem etc.
}
