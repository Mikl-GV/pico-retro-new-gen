/*  H3 port of UKNCBTL: IDE hard drive is not needed for floppy games.
    This stub keeps CMotherboard/CHardDrive linkable without file I/O.
    UKNCBTL is LGPLv3, see ../LICENSE. */

#include "stdafx.h"
#include "emubase/Emubase.h"

CHardDrive::CHardDrive()
{
    m_fpFile = nullptr;
    m_okReadOnly = true;
    m_okInverted = false;
    m_status = 0;
    m_error = 0;
    m_command = 0;
    m_numcylinders = 0;
    m_numheads = 0;
    m_numsectors = 0;
    m_curcylinder = 0;
    m_curhead = 0;
    m_cursector = 0;
    m_curheadreg = 0;
    m_sectorcount = 0;
    m_bufferoffset = 0;
    m_timeoutcount = 0;
    m_timeoutevent = 0;
    memset(m_buffer, 0, sizeof(m_buffer));
}

CHardDrive::~CHardDrive()
{
}

void CHardDrive::Reset()
{
}

bool CHardDrive::AttachImage(LPCTSTR)
{
    return false;
}

void CHardDrive::DetachImage()
{
}

uint16_t CHardDrive::ReadPort(uint16_t)
{
    return 0;
}

void CHardDrive::WritePort(uint16_t, uint16_t)
{
}

void CHardDrive::Periodic()
{
}
