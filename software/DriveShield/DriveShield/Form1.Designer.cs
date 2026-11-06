
namespace DriveShield
{
    partial class Form1
    {
        /// <summary>Required designer variable.</summary>
        private System.ComponentModel.IContainer components = null;

        /// <summary>Clean up any resources being used.</summary>
        protected override void Dispose(bool disposing)
        {
            if (disposing && (components != null))
            {
                components.Dispose();
            }
            base.Dispose(disposing);
        }

        #region Windows Form Designer generated code

        private void InitializeComponent()
        {
            lblPort = new Label();
            cmbPort = new ComboBox();
            btnRefresh = new Button();
            btnConnect = new Button();
            lblStatus = new Label();
            lblSpeed = new Label();
            nudSpeed = new NumericUpDown();
            lblRpm = new Label();
            nudRpm = new NumericUpDown();
            lblReqCount = new Label();
            lblRespCount = new Label();
            btnClear = new Button();
            rtbLog = new RichTextBox();
            lblCoolant = new Label();
            nudCoolant = new NumericUpDown();
            lblLoad = new Label();
            nudLoad = new NumericUpDown();
            ((System.ComponentModel.ISupportInitialize)nudSpeed).BeginInit();
            ((System.ComponentModel.ISupportInitialize)nudRpm).BeginInit();
            ((System.ComponentModel.ISupportInitialize)nudCoolant).BeginInit();
            ((System.ComponentModel.ISupportInitialize)nudLoad).BeginInit();
            SuspendLayout();
            // 
            // lblPort
            // 
            lblPort.AutoSize = true;
            lblPort.Location = new Point(16, 10);
            lblPort.Name = "lblPort";
            lblPort.Size = new Size(45, 23);
            lblPort.TabIndex = 0;
            lblPort.Text = "Port:";
            // 
            // cmbPort
            // 
            cmbPort.DropDownStyle = ComboBoxStyle.DropDownList;
            cmbPort.Location = new Point(68, 10);
            cmbPort.Name = "cmbPort";
            cmbPort.Size = new Size(110, 29);
            cmbPort.TabIndex = 1;
            // 
            // btnRefresh
            // 
            btnRefresh.Location = new Point(184, 10);
            btnRefresh.Name = "btnRefresh";
            btnRefresh.Size = new Size(134, 47);
            btnRefresh.TabIndex = 2;
            btnRefresh.Text = "Refresh";
            btnRefresh.Click += btnRefresh_Click;
            // 
            // btnConnect
            // 
            btnConnect.Location = new Point(324, 10);
            btnConnect.Name = "btnConnect";
            btnConnect.Size = new Size(141, 47);
            btnConnect.TabIndex = 3;
            btnConnect.Text = "Connect";
            btnConnect.Click += btnConnect_Click;
            // 
            // lblStatus
            // 
            lblStatus.AutoSize = true;
            lblStatus.ForeColor = Color.Firebrick;
            lblStatus.Location = new Point(635, 27);
            lblStatus.Name = "lblStatus";
            lblStatus.Size = new Size(128, 23);
            lblStatus.TabIndex = 4;
            lblStatus.Text = "● Disconnected";
            // 
            // lblSpeed
            // 
            lblSpeed.AutoSize = true;
            lblSpeed.Location = new Point(16, 77);
            lblSpeed.Name = "lblSpeed";
            lblSpeed.Size = new Size(116, 23);
            lblSpeed.TabIndex = 5;
            lblSpeed.Text = "Speed (km/h):";
            // 
            // nudSpeed
            // 
            nudSpeed.Location = new Point(156, 74);
            nudSpeed.Maximum = new decimal(new int[] { 255, 0, 0, 0 });
            nudSpeed.Name = "nudSpeed";
            nudSpeed.Size = new Size(99, 29);
            nudSpeed.TabIndex = 6;
            nudSpeed.ValueChanged += nudSpeed_ValueChanged;
            // 
            // lblRpm
            // 
            lblRpm.AutoSize = true;
            lblRpm.Location = new Point(261, 74);
            lblRpm.Name = "lblRpm";
            lblRpm.Size = new Size(49, 23);
            lblRpm.TabIndex = 7;
            lblRpm.Text = "RPM:";
            // 
            // nudRpm
            // 
            nudRpm.Increment = new decimal(new int[] { 100, 0, 0, 0 });
            nudRpm.Location = new Point(324, 72);
            nudRpm.Maximum = new decimal(new int[] { 16383, 0, 0, 0 });
            nudRpm.Name = "nudRpm";
            nudRpm.Size = new Size(100, 29);
            nudRpm.TabIndex = 8;
            nudRpm.Value = new decimal(new int[] { 800, 0, 0, 0 });
            nudRpm.ValueChanged += nudRpm_ValueChanged;
            // 
            // lblReqCount
            // 
            lblReqCount.AutoSize = true;
            lblReqCount.Location = new Point(1086, 80);
            lblReqCount.Name = "lblReqCount";
            lblReqCount.Size = new Size(96, 23);
            lblReqCount.TabIndex = 9;
            lblReqCount.Text = "Requests: 0";
            // 
            // lblRespCount
            // 
            lblRespCount.AutoSize = true;
            lblRespCount.ForeColor = Color.SeaGreen;
            lblRespCount.Location = new Point(1201, 80);
            lblRespCount.Name = "lblRespCount";
            lblRespCount.Size = new Size(81, 23);
            lblRespCount.TabIndex = 10;
            lblRespCount.Text = "Replies: 0";
            // 
            // btnClear
            // 
            btnClear.Anchor = AnchorStyles.Top | AnchorStyles.Right;
            btnClear.Location = new Point(1346, 27);
            btnClear.Name = "btnClear";
            btnClear.Size = new Size(119, 66);
            btnClear.TabIndex = 11;
            btnClear.Text = "Clear log";
            btnClear.Click += btnClear_Click;
            // 
            // rtbLog
            // 
            rtbLog.Anchor = AnchorStyles.Top | AnchorStyles.Bottom | AnchorStyles.Left | AnchorStyles.Right;
            rtbLog.BackColor = Color.DarkSlateBlue;
            rtbLog.BorderStyle = BorderStyle.None;
            rtbLog.Font = new Font("Consolas", 9.75F);
            rtbLog.ForeColor = Color.Gainsboro;
            rtbLog.Location = new Point(12, 128);
            rtbLog.Name = "rtbLog";
            rtbLog.ReadOnly = true;
            rtbLog.Size = new Size(1421, 754);
            rtbLog.TabIndex = 12;
            rtbLog.Text = "";
            rtbLog.WordWrap = false;
            // 
            // lblCoolant
            // 
            lblCoolant.AutoSize = true;
            lblCoolant.Location = new Point(438, 74);
            lblCoolant.Name = "lblCoolant";
            lblCoolant.Size = new Size(149, 23);
            lblCoolant.TabIndex = 13;
            lblCoolant.Text = "Coolant Temp (T): ";
            // 
            // nudCoolant
            // 
            nudCoolant.Location = new Point(593, 72);
            nudCoolant.Maximum = new decimal(new int[] { 255, 0, 0, 0 });
            nudCoolant.Name = "nudCoolant";
            nudCoolant.Size = new Size(99, 29);
            nudCoolant.TabIndex = 14;
            // 
            // lblLoad
            // 
            lblLoad.AutoSize = true;
            lblLoad.Location = new Point(698, 72);
            lblLoad.Name = "lblLoad";
            lblLoad.Size = new Size(133, 23);
            lblLoad.TabIndex = 15;
            lblLoad.Text = "Engine Load (%)";
            lblLoad.Click += lblLoad_Click;
            // 
            // nudLoad
            // 
            nudLoad.Location = new Point(837, 70);
            nudLoad.Maximum = new decimal(new int[] { 16383, 0, 0, 0 });
            nudLoad.Name = "nudLoad";
            nudLoad.Size = new Size(100, 29);
            nudLoad.TabIndex = 16;
            nudLoad.Value = new decimal(new int[] { 800, 0, 0, 0 });
            // 
            // Form1
            // 
            AutoScaleDimensions = new SizeF(9F, 21F);
            AutoScaleMode = AutoScaleMode.Font;
            ClientSize = new Size(1494, 894);
            Controls.Add(lblCoolant);
            Controls.Add(nudCoolant);
            Controls.Add(lblLoad);
            Controls.Add(nudLoad);
            Controls.Add(lblPort);
            Controls.Add(cmbPort);
            Controls.Add(btnRefresh);
            Controls.Add(btnConnect);
            Controls.Add(lblStatus);
            Controls.Add(lblSpeed);
            Controls.Add(nudSpeed);
            Controls.Add(lblRpm);
            Controls.Add(nudRpm);
            Controls.Add(lblReqCount);
            Controls.Add(lblRespCount);
            Controls.Add(btnClear);
            Controls.Add(rtbLog);
            Font = new Font("Segoe UI", 9.75F);
            MinimumSize = new Size(700, 400);
            Name = "Form1";
            StartPosition = FormStartPosition.CenterScreen;
            Text = "DriveShield ECU Sim";
            FormClosing += Form1_FormClosing;
            Load += Form1_Load;
            ((System.ComponentModel.ISupportInitialize)nudSpeed).EndInit();
            ((System.ComponentModel.ISupportInitialize)nudRpm).EndInit();
            ((System.ComponentModel.ISupportInitialize)nudCoolant).EndInit();
            ((System.ComponentModel.ISupportInitialize)nudLoad).EndInit();
            ResumeLayout(false);
            PerformLayout();
        }

        #endregion

        private Label lblPort;
        private ComboBox cmbPort;
        private Button btnRefresh;
        private Button btnConnect;
        private Label lblStatus;
        private Label lblSpeed;
        private NumericUpDown nudSpeed;
        private Label lblRpm;
        private NumericUpDown nudRpm;
        private Label lblReqCount;
        private Label lblRespCount;
        private Button btnClear;
        private RichTextBox rtbLog;
        private Label lblCoolant;
        private NumericUpDown nudCoolant;
        private Label lblLoad;
        private NumericUpDown nudLoad;

    }
}