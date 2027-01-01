
#include "AF.h"
#include "OSAL.h"
#include "OSAL_Clock.h"
#include "OSAL_PwrMgr.h"
#include "ZComDef.h"
#include "ZDApp.h"
#include "ZDObject.h"
#include "math.h"

#include "nwk_util.h"
#include "zcl.h"
#include "zcl_app.h"
#include "zcl_diagnostic.h"
#include "zcl_general.h"
#include "zcl_ms.h"
#include "zcl_ss.h"

#include "bdb.h"
#include "bdb_interface.h"

#include "gp_interface.h"

#include "Debug.h"

#include "OnBoard.h"

#include "commissioning.h"
#include "factory_reset.h"
/* HAL */

#include "hal_adc.h"
#include "hal_drivers.h"
#include "hal_key.h"
#include "hal_led.h"

#include "utils.h"
#include "version.h"

#include <stdint.h>
/*********************************************************************
 * MACROS
 */

/*********************************************************************
 * CONSTANTS
 */

/*********************************************************************
 * TYPEDEFS
 */

/*********************************************************************
 * GLOBAL VARIABLES
 */
byte zclApp_TaskID;

// Структура для отправки отчета
//afAddrType_t zclApp_DstAddr;
// Номер сообщения
uint8 SeqNum = 0;

/*********************************************************************
 * GLOBAL FUNCTIONS
 */
void user_delay_ms(uint32_t period);
void user_delay_ms(uint32_t period) { MicroWait(period * 1000); }
/*********************************************************************
 * LOCAL VARIABLES
 */

afAddrType_t indirect_DstAddr = {.addrMode = (afAddrMode_t)afAddr16Bit, .endPoint = 1, .addr.shortAddr = 0};

//uint8 zclApp_ZoneID;

/*********************************************************************
 * LOCAL FUNCTIONS
 */
static void zclApp_Report(void);
static void zclApp_ReadSensors(void);
static void zclApp_BasicResetCB(void);
static void zclApp_RestoreAttributesFromNV(void);
static void zclApp_SaveAttributesToNV(void);
static void zclApp_HandleKeys(byte portAndAction, byte keyCode);
static ZStatus_t zclApp_ReadWriteAuthCB(afAddrType_t *srcAddr, zclAttrRec_t *pAttr, uint8 oper);

static ZStatus_t zclApp_EnrollResponseCB(zclZoneEnrollRsp_t *rsp);

static uint8 zclApp_ProcessInReadRspCmd(zclIncomingMsg_t *pInMsg);

// Обновление времени
void zclApp_UpdateClock(void);

// Отправка данных
void zclApp_ReportCluster(uint8 endPoint, uint16 cluster);

static bool zclApp_in_time(void);

// Отправка протечки
static void zclApp_SendChangeNotification(uint8 endPoint, uint8 value);
//      
static void zclApp_ApplyPump(uint8 pump, bool value);
static void zclApp_StopPump(uint16 timer);

// Время
static void zclApp_reqLocalTime(void);
static uint8 zclApp_ProcessInReadRspCmd(zclIncomingMsg_t *pInMsg);

/*********************************************************************
 * ZCL General Profile Callback table
 */
static zclGeneral_AppCallbacks_t zclApp_CmdCallbacks = {
    zclApp_BasicResetCB, // Basic Cluster Reset command
    NULL,                // Identify Trigger Effect command
    zclApp_OnOffCB,      // On/Off cluster commands
    NULL,                // On/Off cluster enhanced command Off with Effect
    NULL,                // On/Off cluster enhanced command On with Recall Global Scene
    NULL,                // On/Off cluster enhanced command On with Timed Off
    NULL,                // RSSI Location command
    NULL                 // RSSI Location Response command
};

/*********************************************************************
* ZCL SS Profile Callback table
*/
static zclSS_AppCallbacks_t zclApp_SSCmdCallbacks =
{
  NULL,                                         // Change Notification command
  NULL,                                         // Enroll Request command
  zclApp_EnrollResponseCB,       // Enroll Reponse command
  NULL,                                         // Initiate Normal Operation Mode command
  NULL,                                         // Initiate Test Mode command
  NULL,                                         // Arm command
  NULL,                                         // Bypass command
  NULL,                                         // Emergency command
  NULL,                                         // Fire command
  NULL,                                         // Panic command
  NULL,                                         // Get Zone ID Map command
  NULL,                                         // Get Zone Information Command
  NULL,                                         // Get Panel Status Command
  NULL,                                         // Get Bypassed Zone List Command
  NULL,                                         // Get Zone Status Command
  NULL,                                         // ArmResponse command
  NULL,                                         // Get Zone ID Map Response command     
  NULL,                                         // Get Zone Information Response command     
  NULL,                                         // Zone Status Changed command     
  NULL,                                         // Panel Status Changed command     
  NULL,                                         // Get Panel Status Response command     
  NULL,                                         // Set Bypassed Zone List command     
  NULL,                                         // Bypass Response command     
  NULL,                                         // Get Zone Status Response command     
  NULL,                                         // Start Warning command
  NULL                                          // Squawk command                              
};

void zclApp_Init(byte task_id) {
/*
// Переводим P2.1 и P2.2 в режим обычного GPIO
P2SEL &= ~(BV(1) | BV(2));

// Настраиваем на вход
P2DIR &= ~(BV(1) | BV(2));

// Включаем подтяжку к VCC (Pull-up) для всего порта P2 (бит 7 = 0)
P2INP &= ~BV(7);
*/
  zclApp_RestoreAttributesFromNV();

  zclApp_TaskID = task_id;

  bdb_RegisterSimpleDescriptor(&zclApp_FirstPumpEP);
  zclGeneral_RegisterCmdCallbacks(zclApp_FirstPumpEP.EndPoint, &zclApp_CmdCallbacks);
  zcl_registerAttrList(zclApp_FirstPumpEP.EndPoint, zclApp_AttrsFirstPumpEPCount, zclApp_AttrsFirstPumpEP);
  zcl_registerReadWriteCB(zclApp_FirstPumpEP.EndPoint, NULL, zclApp_ReadWriteAuthCB);

  bdb_RegisterSimpleDescriptor(&zclApp_SecondPumpEP);
  zclGeneral_RegisterCmdCallbacks(zclApp_SecondPumpEP.EndPoint, &zclApp_CmdCallbacks);
  zcl_registerAttrList(zclApp_SecondPumpEP.EndPoint, zclApp_AttrsSecondPumpEPCount, zclApp_AttrsSecondPumpEP);
  zcl_registerReadWriteCB(zclApp_SecondPumpEP.EndPoint, NULL, zclApp_ReadWriteAuthCB);

  bdb_RegisterSimpleDescriptor(&zclApp_ThirdPumpEP);
  zclGeneral_RegisterCmdCallbacks(zclApp_ThirdPumpEP.EndPoint, &zclApp_CmdCallbacks);
  zcl_registerAttrList(zclApp_ThirdPumpEP.EndPoint, zclApp_AttrsThirdPumpEPCount, zclApp_AttrsThirdPumpEP);
  zcl_registerReadWriteCB(zclApp_ThirdPumpEP.EndPoint, NULL, zclApp_ReadWriteAuthCB);

#ifdef FIVE_PUMPS

  bdb_RegisterSimpleDescriptor(&zclApp_FourthPumpEP);
  zclGeneral_RegisterCmdCallbacks(zclApp_FourthPumpEP.EndPoint, &zclApp_CmdCallbacks);
  zcl_registerAttrList(zclApp_FourthPumpEP.EndPoint, zclApp_AttrsFourthPumpEPCount, zclApp_AttrsFourthPumpEP);
  zcl_registerReadWriteCB(zclApp_FourthPumpEP.EndPoint, NULL, zclApp_ReadWriteAuthCB);

  bdb_RegisterSimpleDescriptor(&zclApp_FifthPumpEP);
  zclGeneral_RegisterCmdCallbacks(zclApp_FifthPumpEP.EndPoint, &zclApp_CmdCallbacks);
  zcl_registerAttrList(zclApp_FifthPumpEP.EndPoint, zclApp_AttrsFifthPumpEPCount, zclApp_AttrsFifthPumpEP);
  zcl_registerReadWriteCB(zclApp_FifthPumpEP.EndPoint, NULL, zclApp_ReadWriteAuthCB);

#endif
    
  bdb_RegisterSimpleDescriptor(&zclApp_AllPumpsEP);
  zclGeneral_RegisterCmdCallbacks(zclApp_AllPumpsEP.EndPoint, &zclApp_CmdCallbacks);
  zcl_registerAttrList(zclApp_AllPumpsEP.EndPoint, zclApp_AttrsAllPumpsEPCount, zclApp_AttrsAllPumpsEP);
  zcl_registerReadWriteCB(zclApp_AllPumpsEP.EndPoint, NULL, zclApp_ReadWriteAuthCB);

  bdb_RegisterSimpleDescriptor(&zclApp_BeeperEP);
  zclGeneral_RegisterCmdCallbacks(zclApp_BeeperEP.EndPoint, &zclApp_CmdCallbacks);
  zcl_registerAttrList(zclApp_BeeperEP.EndPoint, zclApp_AttrsBeeperEPCount, zclApp_AttrsBeeperEP);
  zcl_registerReadWriteCB(zclApp_BeeperEP.EndPoint, NULL, zclApp_ReadWriteAuthCB);

  bdb_RegisterSimpleDescriptor(&zclApp_WaterLeakEP);
  zclGeneral_RegisterCmdCallbacks(zclApp_WaterLeakEP.EndPoint, &zclApp_CmdCallbacks);
  zclSS_RegisterCmdCallbacks( zclApp_WaterLeakEP.EndPoint, &zclApp_SSCmdCallbacks );
  zcl_registerAttrList(zclApp_WaterLeakEP.EndPoint, zclApp_AttrsWaterLeakEPCount, zclApp_AttrsWaterLeakEP);
  zcl_registerReadWriteCB(zclApp_WaterLeakEP.EndPoint, NULL, zclApp_ReadWriteAuthCB);

  zcl_registerForMsg(zclApp_TaskID);
  RegisterForKeys(zclApp_TaskID);

  LREP("Build %s \r\n", zclApp_DateCodeNT);

  osal_start_reload_timer(zclApp_TaskID, APP_REPORT_EVT, APP_REPORT_DELAY);
  osal_start_reload_timer(zclApp_TaskID, APP_REQ_TIME_EVT, INIT_REQ_TIME_INTERVAL);
}

static void zclApp_HandleKeys(byte portAndAction, byte keyCode) 
{
  uint8 alarmBefore = zclApp_Alarm;

  LREP("keyCode =0x%x \r\n", keyCode);

  if (keyCode & HAL_KEY_SW_1){
    zclFactoryResetter_HandleKeys(portAndAction, keyCode);
    zclCommissioning_HandleKeys(portAndAction, keyCode);
  }

  if ((portAndAction & HAL_KEY_PRESS) && ((keyCode & HAL_KEY_SW_2) || (keyCode & HAL_KEY_SW_3) || (keyCode & HAL_KEY_SW_4))) {
    if (zclApp_Alarm & SS_IAS_ZONE_STATUS_ALARM1_ALARMED) {
      zclApp_Alarm = 0x0;//^= SS_IAS_ZONE_STATUS_ALARM1_ALARMED;
      zclApp_SendChangeNotification(WATER_LEAK_ENDPOINT, zclApp_Alarm);
      if (zclApp_Beeper && zclApp_Config.BeeperOnLeak) {
        zclApp_Beeper = FALSE;
        zclApp_ReportCluster(BEEPER_ENDPOINT, GEN_ON_OFF);
        HalLedSet(HAL_LED_5, HAL_LED_MODE_OFF);
      }
      zclGeneral_SendOnOff_CmdOff(zclApp_WaterLeakEP.EndPoint, &indirect_DstAddr, TRUE, bdb_getZCLFrameCounter());
    }
    else {
      for(uint8 pump = 0; pump < PUMPS; pump++ ){
        uint8 hal_key_sw = 1 << (pump + 1);
        if (keyCode & hal_key_sw){
          zclApp_Pumps[pump] = !zclApp_Pumps[pump];
          zclApp_ApplyPump(pump, zclApp_Pumps[pump]);
        } 
      }

    }
  }

  // Leakage
  if ((portAndAction & HAL_KEY_PRESS) && (keyCode & HAL_KEY_SW_7))
    zclApp_Alarm |= SS_IAS_ZONE_STATUS_ALARM1_ALARMED;
  else
    if ((zclApp_Alarm & SS_IAS_ZONE_STATUS_ALARM1_ALARMED) && zclApp_Config.NoNeedButton) {
      zclApp_Alarm ^= SS_IAS_ZONE_STATUS_ALARM1_ALARMED;
    }
  // Empty
  if ((portAndAction & HAL_KEY_PRESS) && (keyCode & HAL_KEY_SW_8))
    zclApp_Alarm |= SS_IAS_ZONE_STATUS_ALARM2_ALARMED;
  else
    if (zclApp_Alarm & SS_IAS_ZONE_STATUS_ALARM2_ALARMED)
      zclApp_Alarm ^= SS_IAS_ZONE_STATUS_ALARM2_ALARMED;
  if (zclApp_Alarm & SS_IAS_ZONE_STATUS_ALARM1_ALARMED) {
    if (!(alarmBefore & SS_IAS_ZONE_STATUS_ALARM1_ALARMED)) {
      for(uint8 pump = 0; pump < PUMPS; pump++ ){
          if (zclApp_Pumps[pump]) {
            zclApp_Pumps[pump] = FALSE;
            zclApp_ApplyPump(pump, zclApp_Pumps[pump]);
          }
        }

      if (zclApp_Config.BeeperOnLeak) {
        zclApp_Beeper = TRUE;
        HalLedSet(HAL_LED_5, HAL_LED_MODE_ON);
        zclApp_ReportCluster(BEEPER_ENDPOINT, GEN_ON_OFF);
      }
      
      zclGeneral_SendOnOff_CmdOn(zclApp_WaterLeakEP.EndPoint, &indirect_DstAddr, FALSE, bdb_getZCLFrameCounter());
    }
  }
  else
    if (zclApp_Beeper && zclApp_Config.BeeperOnLeak && zclApp_Config.NoNeedButton) {
        zclApp_Beeper = FALSE;
        zclApp_ReportCluster(BEEPER_ENDPOINT, GEN_ON_OFF);
        HalLedSet(HAL_LED_5, HAL_LED_MODE_OFF);
      }

  if (alarmBefore != zclApp_Alarm)
    zclApp_SendChangeNotification(WATER_LEAK_ENDPOINT, zclApp_Alarm);
  
}

uint16 zclApp_event_loop(uint8 task_id, uint16 events) {
//    LREP("events 0x%x \r\n", events);
    if (events & SYS_EVENT_MSG) {
        afIncomingMSGPacket_t *MSGpkt;
        while ((MSGpkt = (afIncomingMSGPacket_t *)osal_msg_receive(zclApp_TaskID))) {
//            LREP("MSGpkt->hdr.event 0x%X clusterId=0x%X\r\n", MSGpkt->hdr.event, MSGpkt->clusterId);
            switch (MSGpkt->hdr.event) {
            case KEY_CHANGE:
//                LREP("KEY_CHANGE\r\n");
                zclApp_HandleKeys(((keyChange_t *)MSGpkt)->state, ((keyChange_t *)MSGpkt)->keys);
                break;

            case ZCL_INCOMING_MSG:
                if (((zclIncomingMsg_t *)MSGpkt)->attrCmd) {
                  zclApp_ProcessInReadRspCmd( (zclIncomingMsg_t *)MSGpkt );
                  osal_mem_free(((zclIncomingMsg_t *)MSGpkt)->attrCmd);
                }
                break;

            default:
                break;
            }

            // Release the memory
            osal_msg_deallocate((uint8 *)MSGpkt);
        }
        // return unprocessed events
        return (events ^ SYS_EVENT_MSG);
    }
    if (events & APP_REPORT_EVT) {
        LREPMaster("APP_REPORT_EVT\r\n");
        zclApp_Report();
        return (events ^ APP_REPORT_EVT);
    }

    if (events & APP_SAVE_ATTRS_EVT) {
        LREPMaster("APP_SAVE_ATTRS_EVT\r\n");
        zclApp_SaveAttributesToNV();
        return (events ^ APP_SAVE_ATTRS_EVT);
    }
    if (events & APP_READ_SENSORS_EVT) {
        LREPMaster("APP_READ_SENSORS_EVT\r\n");
        zclApp_ReadSensors();
        return (events ^ APP_READ_SENSORS_EVT);
    }
    if (events & APP_STOP_PUMP_1_EVT) {
        LREPMaster("APP_STOP_PUMP_1_EVT\r\n");
        zclApp_StopPump(APP_STOP_PUMP_1_EVT);
        return (events ^ APP_STOP_PUMP_1_EVT);
    }
    if (events & APP_STOP_PUMP_2_EVT) {
        LREPMaster("APP_STOP_PUMP_2_EVT\r\n");
        zclApp_StopPump(APP_STOP_PUMP_2_EVT);
        return (events ^ APP_STOP_PUMP_2_EVT);
    }
    if (events & APP_STOP_PUMP_3_EVT) {
        LREPMaster("APP_STOP_PUMP_3_EVT\r\n");
        zclApp_StopPump(APP_STOP_PUMP_3_EVT);
        return (events ^ APP_STOP_PUMP_3_EVT);
    }
#ifdef FIVE_PUMPS 
    if (events & APP_STOP_PUMP_4_EVT) {
        LREPMaster("APP_STOP_PUMP_4_EVT\r\n");
        zclApp_StopPump(APP_STOP_PUMP_4_EVT);
        return (events ^ APP_STOP_PUMP_4_EVT);
    }
    if (events & APP_STOP_PUMP_5_EVT) {
        LREPMaster("APP_STOP_PUMP_5_EVT\r\n");
        zclApp_StopPump(APP_STOP_PUMP_5_EVT);
        return (events ^ APP_STOP_PUMP_5_EVT);
    }
#endif
    if (events & APP_REQ_TIME_EVT) {
      LREPMaster("APP_REQ_TIME_EVT\r\n");
      zclApp_reqLocalTime();      
      return (events ^ APP_REQ_TIME_EVT);
    }

    return 0;
}

static void zclApp_Report(void) {
  osal_start_reload_timer(zclApp_TaskID, APP_READ_SENSORS_EVT, 100); 
}

static void zclApp_BasicResetCB(void) {
    LREPMaster("BasicResetCB\r\n");
    zclApp_ResetAttributesToDefaultValues();
    zclApp_SaveAttributesToNV();
}

static ZStatus_t zclApp_ReadWriteAuthCB(afAddrType_t *srcAddr, zclAttrRec_t *pAttr, uint8 oper) {
    LREPMaster("AUTH CB called\r\n");
    osal_start_timerEx(zclApp_TaskID, APP_SAVE_ATTRS_EVT, 2000);
    return ZSuccess;
}

static void zclApp_SaveAttributesToNV(void) {
    uint8 writeStatus = osal_nv_write(NW_APP_CONFIG, 0, sizeof(application_config_t), &zclApp_Config);
    LREP("Saving attributes to NV write=%d\r\n", writeStatus);
    LREP("Beeper=%d\r\n", zclApp_Config.BeeperOnLeak);
    LREP("dur1=%d\r\n", zclApp_Config.PumpDurations[0]);
    LREP("dur2=%d\r\n", zclApp_Config.PumpDurations[1]);
    LREP("dur3=%d\r\n", zclApp_Config.PumpDurations[2]);
}

static void zclApp_RestoreAttributesFromNV(void) {
    uint8 status = osal_nv_item_init(NW_APP_CONFIG, sizeof(application_config_t), NULL);
    LREP("Restoring attributes from NV  status=%d \r\n", status);
    if (status == NV_ITEM_UNINIT) {
        uint8 writeStatus = osal_nv_write(NW_APP_CONFIG, 0, sizeof(application_config_t), &zclApp_Config);
        LREP("NV was empty, writing %d\r\n", writeStatus);
    }
    if (status == ZSUCCESS) {
        LREPMaster("Reading from NV\r\n");
        osal_nv_read(NW_APP_CONFIG, 0, sizeof(application_config_t), &zclApp_Config);
    }
}

// Обработчик команд кластера OnOff
static void zclApp_OnOffCB(uint8 cmd)
{
  afIncomingMSGPacket_t *pPtr = zcl_getRawAFMsg();

  uint8 pump = pPtr->endPoint - 1;
  uint8 i;
  bool OldPumps[PUMPS];

  if (pPtr->endPoint <= ALL_PUMPS_ENDPOINT)  {
        LREPMaster("PUMPS1\r\n");
    
    for (i = 0; i < PUMPS; i++ )
      OldPumps[i] = zclApp_Pumps[i];
        LREPMaster("PUMPS2\r\n");
    
    switch (cmd) {
      case COMMAND_ON: 
        for (i = 0; i < PUMPS; i++)
          if ((i == pump) || (pPtr->endPoint == ALL_PUMPS_ENDPOINT))
            zclApp_Pumps[i] = TRUE;
        break;
      case COMMAND_OFF: 
        for (i = 0; i < PUMPS; i++)
          if ((i == pump) || (pPtr->endPoint == ALL_PUMPS_ENDPOINT))
            zclApp_Pumps[i] = FALSE;
        break;
      case COMMAND_TOGGLE: {
        if (pump  < PUMPS)
          zclApp_Pumps[pump] = !zclApp_Pumps[pump];
      }
    }

    for (i = 0; i < PUMPS; i++ )
      if (OldPumps[i] != zclApp_Pumps[i]) 
        zclApp_ApplyPump(i, zclApp_Pumps[i]);

  }
  
  if (pPtr->endPoint == BEEPER_ENDPOINT) {
    switch (cmd) {
      case COMMAND_ON: {
        zclApp_Beeper = TRUE;
        break;
      }
      case COMMAND_OFF: {
        if (!(zclApp_Alarm & SS_IAS_ZONE_STATUS_ALARM1_ALARMED)) 
          zclApp_Beeper = FALSE;
        break;
      }
      case COMMAND_TOGGLE: {
        if (!(zclApp_Alarm & SS_IAS_ZONE_STATUS_ALARM1_ALARMED)) 
          zclApp_Beeper = zclApp_Beeper;
        break;
      }
    }
    HalLedSet(HAL_LED_5, zclApp_Beeper ? HAL_LED_MODE_ON : HAL_LED_MODE_OFF);
  }
  
}

static void zclApp_ApplyPump(uint8 pump, bool value)
{
  HalLedSet(1 << (pump + 1), value ? HAL_LED_MODE_ON : HAL_LED_MODE_OFF);
  zclApp_ReportCluster(pump + 1, GEN_ON_OFF);
  if (value && (zclApp_Config.PumpDurations[pump] > 0))
    osal_start_timerEx(zclApp_TaskID, 1 << (2 + pump), ((uint32)zclApp_Config.PumpDurations[pump] * (uint32)1000));
  
  bool oldAllPumps = zclApp_Pumps[PUMPS];
  zclApp_Pumps[PUMPS] = TRUE;
  for(uint8 i = 0; i < PUMPS; i++ )
    zclApp_Pumps[PUMPS] &= zclApp_Pumps[i];

  if (zclApp_Pumps[PUMPS] != oldAllPumps)
    zclApp_ReportCluster(ALL_PUMPS_ENDPOINT, GEN_ON_OFF);
 

}

static void zclApp_StopPump(uint16 timer)
{
  uint8 pump = timer >> 3;
  zclApp_Pumps[pump] = FALSE;
  zclApp_ApplyPump(pump, zclApp_Pumps[pump]);
  
  osal_stop_timerEx(zclApp_TaskID, timer);
  osal_clear_event(zclApp_TaskID, timer);
}


static ZStatus_t zclApp_EnrollResponseCB(zclZoneEnrollRsp_t *rsp)
{
  switch(rsp->responseCode)
  {
  case SS_IAS_ZONE_STATUS_ENROLL_RESPONSE_CODE_SUCCESS:
    //Must set the Zone State attribute to Enrolled if succesful
    zclApp_ZoneState = SS_IAS_ZONE_STATE_ENROLLED;
    zclApp_ZoneID = rsp->zoneID;
    break;
  default:
    break;
  }
  
  return (ZStatus_t)(0)  ;
}


static void zclApp_SendChangeNotification(uint8 endPoint, uint8 value)
{
  LREP("LEAK = %d\r\n", value);

  zclApp_ZoneStatus = value;
  
  //generates a Zone Status Change Notification Command
  zclSS_IAS_Send_ZoneStatusChangeNotificationCmd(endPoint, &indirect_DstAddr, zclApp_ZoneStatus, 0, zclApp_ZoneID, 0, 1, 1 );
  
}


static void zclApp_ReadSensors(void) 
{
  static uint8 currentSensorsReadingPhase = 0;

  LREP("currentSensorsReadingPhase %d\r\n", currentSensorsReadingPhase);
    // FYI: split reading sensors into phases, so single call wouldn't block processor
    // for extensive ammount of time
  switch (currentSensorsReadingPhase++) {
  case 0: // 
    HalLedSet(HAL_LED_1, HAL_LED_MODE_BLINK);
    break;
  case 1:
    zclApp_UpdateClock();      
    break;
  case 2:
    zclApp_ReportCluster(FIRST_PUMP_ENDPOINT, GEN_TIME);      
    break;
  default:
    HalLedSet(HAL_LED_1, HAL_LED_MODE_OFF);
    osal_stop_timerEx(zclApp_TaskID, APP_READ_SENSORS_EVT);
    osal_clear_event(zclApp_TaskID, APP_READ_SENSORS_EVT);
    currentSensorsReadingPhase = 0;
    break;
  }
}
static uint8 zclApp_ProcessInReadRspCmd(zclIncomingMsg_t *pInMsg)
{
  LREP("_NIB.nwkDevAddress = 0x%X\r\n", _NIB.nwkDevAddress);
  LREP("pInMsg->srcAddr.addr.shortAddr = 0x%X\r\n", pInMsg->srcAddr.addr.shortAddr);
  if (_NIB.nwkDevAddress == pInMsg->srcAddr.addr.shortAddr)
    return FALSE;
  
  switch(pInMsg->clusterId)
  {
  case SOIL_MOISTURE:
    {
      if (pInMsg->srcAddr.addr.shortAddr == 0)
        return FALSE;

      zclReportCmd_t * readRepCmd = (zclReportCmd_t *) pInMsg->attrCmd;
      uint8 pump = pInMsg->endPoint - 1;
      LREP("SOIL_MOISTURE = %d\r\n", zclApp_SoilMeasuredValue[pump]);
      for(uint8 i = 0; i < readRepCmd->numAttr; i++ ){
        zclReport_t *statusRec = &(readRepCmd->attrList[i]);
        LREP("readRepCmd->attrList[i].attrID = 0x%X\r\n", statusRec->attrID);
        if (statusRec->attrID == ATTRID_SM_MEASURED_VALUE){
          
          zclApp_SoilMeasuredValue[pump] = * ((uint16 *) readRepCmd->attrList[i].attrData);
          LREP("SOIL_MOISTURE = %d\r\n", zclApp_SoilMeasuredValue[pump]);
          zclApp_ReportCluster(pInMsg->endPoint, SOIL_MOISTURE);
    
          if ((zclApp_SoilMeasuredValue[pump] < zclApp_Config.Threshold[pump])
                && (zclApp_in_time() || !zclApp_Config.NoNight)){
            zclApp_Pumps[pump] = TRUE;
            zclApp_ApplyPump(pump, zclApp_Pumps[pump]);
          }
          LREPMaster("OK\r\n");
        }
      }
    }
  break;
  case GEN_TIME:
    {
      zclReadRspCmd_t * readRspCmd = (zclReadRspCmd_t *) pInMsg->attrCmd;
      
      LREP("TIME = %ld\r\n", zclApp_GenTime_LocalTime);
      zclApp_GenTime_LocalTime = * ((uint32 *) readRspCmd ->attrList[0].data);
      zclApp_GenTime_LocalTime %= DAY;
      LREP("TIME = %ld\r\n", zclApp_GenTime_LocalTime);
      osal_setClock(zclApp_GenTime_LocalTime);
      
      zclApp_ReportCluster(FIRST_PUMP_ENDPOINT, GEN_TIME);

      osal_start_reload_timer(zclApp_TaskID, APP_REQ_TIME_EVT, REQ_TIME_INTERVAL);
    }
  break;
  }
  return TRUE;
}

static void zclApp_reqLocalTime(void) {
  
  afAddrType_t *dstAddr;  
  dstAddr = (afAddrType_t *)osal_mem_alloc( sizeof(afAddrType_t));
  dstAddr->addr.shortAddr = 0;
  dstAddr->addrMode = afAddr16Bit;
  dstAddr->endPoint = 1;

  zclReadCmd_t readCmd;
  readCmd.numAttr = 1;
  readCmd.attrID[0] = ATTRID_TIME_LOCAL_TIME; 
  zcl_SendRead(FIRST_PUMP_ENDPOINT, dstAddr, GEN_TIME, &readCmd, ZCL_FRAME_CLIENT_SERVER_DIR, true, SeqNum++);
  osal_mem_free(dstAddr);  
  
  LREPMaster("TIME REQUEST SENT! \r\n");
}

void zclApp_UpdateClock(void)
{
  osalTimeUpdate();
  zclApp_GenTime_LocalTime = osal_getClock();
  
  zclApp_GenTime_LocalTime %= DAY;
 
  LREP("CLOCK = %ld\r\n", osal_getClock());
  LREP("TIME = %ld\r\n", zclApp_GenTime_LocalTime);
  LREP("TIME_LOW = %ld\r\n", zclApp_Config.TimeLow);
  LREP("TIME_HIGH = %ld\r\n", zclApp_Config.TimeHigh);
}

void zclApp_ReportCluster(uint8 endPoint, uint16 cluster)
{
  zclReportCmd_t *pReportCmd;
  pReportCmd = osal_mem_alloc(sizeof(zclReportCmd_t) +
                              (sizeof(zclReport_t)));
  if (pReportCmd != NULL) {
    pReportCmd->numAttr = 1;
    switch(cluster) {
    case GEN_TIME:
      pReportCmd->attrList[0].attrID = ATTRID_TIME_LOCAL_TIME;
      pReportCmd->attrList[0].dataType = ZCL_UINT32;
      pReportCmd->attrList[0].attrData = (void *)(&zclApp_GenTime_LocalTime);
      break;
    case GEN_ON_OFF:
      pReportCmd->attrList[0].attrID = ATTRID_ON_OFF;
      pReportCmd->attrList[0].dataType = ZCL_BOOLEAN;
      if (endPoint < ALL_PUMPS_ENDPOINT)
        pReportCmd->attrList[0].attrData = (void *)(&zclApp_Pumps[endPoint - 1]);
      else
        pReportCmd->attrList[0].attrData = (void *)(&zclApp_Pumps[PUMPS]);
      break;
    case SOIL_MOISTURE:
      pReportCmd->attrList[0].attrID = ATTRID_SM_MEASURED_VALUE;
      pReportCmd->attrList[0].dataType = ZCL_UINT16;
      pReportCmd->attrList[0].attrData = (void *)(&zclApp_SoilMeasuredValue);
      break;
    default:
      break;
    }      
    zcl_SendReportCmd(endPoint, &indirect_DstAddr,
                      cluster, pReportCmd,
                      ZCL_FRAME_CLIENT_SERVER_DIR, true, bdb_getZCLFrameCounter());
  }

  osal_mem_free(pReportCmd);
}

static bool zclApp_in_time(void){

  if (zclApp_Config.TimeLow == zclApp_Config.TimeHigh){
    return TRUE;
  }
  else {
    zclApp_UpdateClock();
    if (zclApp_Config.TimeLow <  zclApp_Config.TimeHigh) {
      return ((zclApp_GenTime_LocalTime >= zclApp_Config.TimeLow) & (zclApp_GenTime_LocalTime <= zclApp_Config.TimeHigh));
    } 
    else {
      return ((zclApp_GenTime_LocalTime < zclApp_Config.TimeLow) ^ (zclApp_GenTime_LocalTime > zclApp_Config.TimeHigh));
    }
  }
}

/****************************************************************************
****************************************************************************/
