// ============================================================================
// cfgvar.cpp - see cfgvar.h
// ============================================================================
#include <string.h>
#include <stdlib.h>

#include "cfgvar.h"

CfgVar *CfgVar::s_head = 0;

CfgVar::CfgVar(const char *name, const char *defaultValue, const char *help)
    : m_next(0), m_name(name), m_help(help ? help : ""),
      m_floatVal(0.0f), m_intVal(0), m_boolVal(false)
{
    m_value[0] = 0;
    if (defaultValue)
    {
        strncpy(m_value, defaultValue, sizeof(m_value) - 1);
        m_value[sizeof(m_value) - 1] = 0;
    }
    UpdateCache();
    // link into the global list (plugin-local; never touches the engine)
    m_next = s_head;
    s_head = this;
}

void CfgVar::UpdateCache()
{
    m_floatVal = (float)atof(m_value);
    m_intVal   = atoi(m_value);
    m_boolVal  = (m_floatVal != 0.0f);
}

void CfgVar::SetValue(const char *v)
{
    if (!v) v = "";
    strncpy(m_value, v, sizeof(m_value) - 1);
    m_value[sizeof(m_value) - 1] = 0;
    UpdateCache();
}

CfgVar *CfgFind(const char *name)
{
    if (!name) return 0;
    for (CfgVar *c = CfgVar::s_head; c; c = c->m_next)
        if (_stricmp(c->Name(), name) == 0)
            return c;
    return 0;
}
