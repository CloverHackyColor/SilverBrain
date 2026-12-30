import QtQuick 2.15
import QtQuick.Controls 2.15
import QtQuick.Layouts 1.15
import Qt.labs.platform 1.1
import SilverBrain 1.0
import Qt.labs.settings 1.0

ApplicationWindow {
    visible: true
    width: 1280
    height: 800
    title: "Silver Brain"
		//palette: Theme.palette
    //color: palette.window 
    //color: "#f6f5f2"
    palette.window:          Theme.windowColor
    palette.windowText:      Theme.windowTextColor
    palette.base:            Theme.baseColor
    palette.text:            Theme.textColor
    palette.alternateBase:   Theme.alternateBaseColor
    palette.button:          Theme.buttonColor
    palette.buttonText:      Theme.buttonTextColor
    palette.highlight:       Theme.highlightColor
    palette.highlightedText: Theme.highlightedTextColor
    palette.link:            Theme.linkColor
    color: Theme.windowColor

		Settings {
				id: appSettings
				property int themeMode: 0   // 0 = как в системе, 1 = светлая, 2 = тёмная
		}


    property string selectedModelPath: ""
    property bool indexAfterEmbeddingLoad: false
		property int streamTargetIndex: -1

		// ── Web settings: оверлей поверх окна ──
    property bool showWebSettings: false

		Component.onCompleted: {
        // Если пользователь ещё не выбрал тему вручную — ставим системную
			if (appSettings.themeMode === 0)
					Theme.dark = systemTheme.isDark
			else
					Theme.dark = appSettings.themeMode === 2
    }

    Loader {
        id: webSettingsLoader
        active: false                      // создаётся по запросу
        source: "WebSettingsPage.qml"
        anchors.fill: parent
        visible: showWebSettings
        z: 100                             // поверх чата и панели
    }


// ── File dialogs ──
    // Универсальная функция для получения локального пути из QML FileDialog
    // Работает в Qt 5.15, Qt 6, Windows, macOS, Linux
    function getLocalPath(fileProperty) {
        var str = fileProperty.toString(); // Безопасно для и url, и для string
        if (str.startsWith("file://")) {
            // Убираем "file://" и декодируем спецсимволы (например, %20 -> пробел)
            str = decodeURIComponent(str.substring(7));
            // Фикс для Windows: превращаем "/C:/path" в "C:/path"
            if (str.length > 2 && str[0] === "/" && str[2] === ":") {
                str = str.substring(1);
            }
        }
        return str;
    }
	FileDialog {
		id: saveDialog
		fileMode: FileDialog.SaveFile
		title: "Save history"
		nameFilters: ["SilverBrain chat (*.json)"]
		defaultSuffix: "json"
		//currentFolder: StandardPaths.writableLocation(StandardPaths.DocumentsLocation)
		folder: Qt.resolvedUrl(StandardPaths.writableLocation(StandardPaths.DocumentsLocation))
		onAccepted: {
			var f = (typeof currentFile !== 'undefined' && currentFile)
					? currentFile : file
			silverBrain.saveHistoryAs(f)
			console.log("Saving history to:", f)
		}
	}
	FileDialog {
		id: loadDialog
		fileMode: FileDialog.OpenFile
		title: "Load history"
		nameFilters: ["SilverBrain chat (*.json)"]
		//currentFolder: StandardPaths.writableLocation(StandardPaths.DocumentsLocation)
		folder: Qt.resolvedUrl(StandardPaths.writableLocation(StandardPaths.DocumentsLocation))
		onAccepted: {
			var f = (typeof currentFile !== 'undefined' && currentFile)
					? currentFile : file
			silverBrain.loadHistoryFrom(f)
			console.log("Load history from:", f)
		}
	}

	FolderDialog {
		id: projectFolderDialog
		title: "Choose project folder to index"
		onAccepted: {
			//silverBrain.projectPath = selectedFolder.toLocalFile()
			silverBrain.projectPath = getLocalPath(folder)
			silverBrain.buildIndex()
		}
	}

	FileDialog {
		id: embeddingModelDialog
		title: "Choose embedding model"
		nameFilters: ["GGUF model (*.gguf)"]
		onAccepted: {
			var fileProp = (typeof selectedFile !== 'undefined') ? selectedFile : file
			var path = getLocalPath(fileProp)
			indexAfterEmbeddingLoad = true
			statusLabel.text = "Embedding model loading..."
			silverBrain.loadEmbeddingModel(path)
		}
	}
	FileDialog {
		id: modelFileDialog
		title: "Choose model file"
		nameFilters: ["GGUF model (*.gguf)"]
		//selectedNameFilterExtensions: ["*.gguf"]
		onAccepted: {
			// currentFile — локальный URL выбранного файла

			// Используем selectedFile (Qt6) или file (Qt5.15) через нашу функцию
			var fileProp = (typeof selectedFile !== 'undefined') ? selectedFile : file;
			var path = getLocalPath(fileProp);
			
			selectedModelPath = path;
			// Берем только имя файла для отображения в поле
			var fileName = path.substring(Math.max(path.lastIndexOf("/"), path.lastIndexOf("\\")) + 1);
			modelPathField.text = fileName;   
			console.log("Model loading: ", selectedModelPath)
			silverBrain.loadModel(path)  // mmproj будет по-умолчанию ""
		}                                    
	}	
	FileDialog {
		id: attachDialog
		title: "Attach image"
		nameFilters: ["Images (*.png *.jpg *.jpeg *.webp)"]
		onAccepted: {
			var fileProp = (typeof selectedFile !== 'undefined') ? selectedFile : file;
			var path = getLocalPath(fileProp);

			silverBrain.imagePath = path
			console.log("Load image from:", path)
		} 
	}

	  function sendMessage() {
        console.log("### sendMessage v2")
        var message = inputField.text
        var hasImage = silverBrain.imagePath !== ""
        if (message.trim() === "" && !hasImage)
            return

        chatModel.addMessage("user", message)
        if (silverBrain.imagePath !== "") {
            var thumb = chatModel.makeThumbnail(silverBrain.imagePath)
            console.log("### src:", silverBrain.imagePath, "| thumb:", thumb)
            if (thumb !== "")
                chatModel.setLastImage(thumb)
        } else {
            console.log("### imagePath is EMPTY at send time")
        }

        // Пустой ответ ассистента: в него будет стримиться текст по токенам
        chatModel.addMessage("assistant", "")
        chatModel.markStreaming()
        inputField.text = ""
        silverBrain.generateAsync(message, false)

        // Сброс: картинка одноразовая, к следующему сообщению прилипать не должна
        silverBrain.imagePath = ""
    }

    RowLayout {
			anchors.fill: parent
			anchors.margins: 10
			spacing: 8

			// ---- Левая колонка: настройки со скроллом ----
			ScrollView {
					id: settingsScroll
					Layout.preferredWidth: 240   // фикс. ширина — чат не двигается
					Layout.fillHeight: true      // на всю высоту окна
					Layout.alignment: Qt.AlignTop
			// ================= Панель настроек =================
			ColumnLayout {
//				Layout.minimumWidth: 200
//				Layout.maximumWidth: 200
//				Layout.fillHeight: true
//				Layout.fillWidth: false
				width: settingsScroll.width - 20 
				spacing: 8

				// ── Группа 1: Модель ────────────────────────────────
				GroupBox {
					title: "Model prepare"
					Layout.fillWidth: true
					contentItem: ColumnLayout {
						spacing: 6
						Label { text: "Context size"; color: palette.text }
						SpinBox {
							id: ctxSpin
							Layout.fillWidth: true
							from: 10                  // 2^10 = 1024
							to: 17                    // 2^17 = 131072
							stepSize: 1
							editable: true
							value: Math.round(Math.log2(silverBrain.contextSize))
							onValueModified: silverBrain.contextSize = Math.pow(2, value)

							validator: RegularExpressionValidator { regularExpression: /\d{3,6}/ }

							// На экране — сам размер, внутри — экспонента
							textFromValue: function(value, locale) {
								return (Math.pow(2, value)).toLocaleString(Qt.locale(), "f", 0)
							}
							valueFromText: function(text, locale) {
								var n = Number.fromLocaleString(Qt.locale(), text.replace(/\s/g, ""))
								if (isNaN(n)) return value
								return Math.min(to, Math.max(from, Math.round(Math.log2(n))))
							}
						}

						Label { 
							text: "GPU layers: " + silverBrain.nGpuLayers + 
								(silverBrain.nGpuLayers === 0 ? " (CPU only)" : 
								silverBrain.nGpuLayers >= 99 ? " (all GPU)" : ""); 
							color: palette.text
						}
						Slider {
							id: gpuLayersSlider
							Layout.fillWidth: true
							from: 0
							to: 99
							stepSize: 1
							value: silverBrain.nGpuLayers
							
							// Визуальная индикация
							background: Rectangle {
								implicitHeight: 4
								color: palette.button   //"#d9d6cf"
								radius: 2
								Rectangle {
									width: parent.width * (parent.parent.visualPosition)
									height: parent.height
									color: silverBrain.nGpuLayers === 0 ? Theme.warningColor: 
										silverBrain.nGpuLayers >= 99 ? Theme.successColor: Theme.accentColor
									radius: 2
								}
							}
							handle: Rectangle {
								implicitWidth: 16
								implicitHeight: 16
								radius: 8
								color: parent.pressed ? Theme.accentPressedColor: Theme.accentColor
								x: parent.leftPadding + parent.visualPosition * (parent.width - width)
								y: parent.topPadding + parent.height / 2 - height / 2
							}
								// Отправляем сигнал только после паузы 500 мс
							onMoved: {
								gpuDebounceTimer.restart()
							}
						}
						Label {
							Layout.fillWidth: true
							wrapMode: Text.WordWrap
							font.pixelSize: 11
							color: palette.text  //"#6b7280"
							text: {
								if (silverBrain.nGpuLayers === 0)
									return "⚠ CPU mode: stable for multimodal, slower (~3-7 t/s)"
								else if (silverBrain.nGpuLayers >= 99)
									return "✓ Full GPU: fastest for text (~30-60 t/s), may crash with images"
								else
									return "⚖ Partial GPU: " + silverBrain.nGpuLayers + " layers on GPU, rest on CPU"
							}
						}
						// Таймер для debounce
						Timer {
							id: gpuDebounceTimer
							interval: 500  // 500 мс пауза
							repeat: false
							onTriggered: {
								if (gpuLayersSlider.value !== silverBrain.nGpuLayers) {
									silverBrain.nGpuLayers = gpuLayersSlider.value
									console.log("GPU layers changed to:", gpuLayersSlider.value)
								}
							}
						}
						
						Button {
							id: reloadModelBtn
							Layout.fillWidth: true
							text: silverBrain.loading ? "Reloading..." : "Reload model\n after changes"
							enabled: !silverBrain.busy && !silverBrain.loading && selectedModelPath !== ""

							onClicked: {
								statusLabel.text = "Reloading model..."
								silverBrain.reloadModel()
							}

						}

					}
				}
				// ── Группа 2: RAG ───────────────────────────────────
				GroupBox {
					title: "RAG (indexing)"
					Layout.fillWidth: true
					contentItem: ColumnLayout {
						spacing: 6

						Button {
							text: silverBrain.isIndexing ? "Indexing project..." : "Index project"
							Layout.fillWidth: true
							enabled: !silverBrain.busy && !silverBrain.loading &&
									!silverBrain.isIndexing
							onClicked: {
								if (embeddingEngine.loaded)
									projectFolderDialog.open()
								else
									embeddingModelDialog.open()
							}
						}  
						Button {
							id: clearIndexBtn
							property bool armed: false
							text: armed ? "Confirm clear?" : "Clear index"
							Layout.fillWidth: true
							enabled: silverBrain.indexReady || silverBrain.projectPath !== ""
							onClicked: {
								if (armed) {
									silverBrain.deleteIndex()
									armed = false
								} else {
									armed = true
									armTimer.restart()
								}
							}
							Timer {
								id: armTimer
								interval: 3000
								onTriggered: clearIndexBtn.armed = false
							}
						}
						Label {
							Layout.fillWidth: true
							visible: silverBrain.isIndexing || silverBrain.projectPath !== ""
							text: silverBrain.indexingStatus.startsWith("Error:")
									? silverBrain.indexingStatus
									: silverBrain.indexReady && !silverBrain.isIndexing
									? "Project index ready"
									: silverBrain.indexingStatus
							elide: Text.ElideMiddle
						}
						ProgressBar {
							Layout.fillWidth: true
							visible: silverBrain.isIndexing
							from: 0
							to: 1
							value: silverBrain.indexProgress
						}					
					}
				}	

				// ── Группа 3: Генерация ─────────────────────────────
				GroupBox {
					title: "Generation"
					Layout.fillWidth: true
					contentItem: ColumnLayout {
						spacing: 6
						Label { text: "Speculation"; color: palette.text }
						ComboBox {
							id: specModeBox
							Layout.fillWidth: true
							enabled: !silverBrain.busy && !silverBrain.loading
							model: ["Off", "MTP", "N-gram Simple", "N-gram Map", "N-gram Cache"]
							currentIndex: silverBrain.speculationMode
							onActivated: (index) => silverBrain.speculationMode = index
						}
						Label {
							Layout.fillWidth: true
							visible: silverBrain.speculationMode === 1 && !silverBrain.mtpAvailable
							text: "This model has no MTP — N-gram still works"
							font.pixelSize: 11
							wrapMode: Text.WordWrap
						}

						Label { text: "Temperature: " + silverBrain.temperature.toFixed(2); color: palette.text }
						Slider {
							Layout.fillWidth: true
							from: 0; to: 2; stepSize: 0.05
							value: silverBrain.temperature
							onMoved: silverBrain.temperature = value
						}
						Label { text: "Repeat penalty: " + silverBrain.repeatPenalty.toFixed(2); color: palette.text }
						Slider {
							Layout.fillWidth: true
							from: 1; to: 2; stepSize: 0.05
							value: silverBrain.repeatPenalty
							onMoved: silverBrain.repeatPenalty = value
						}

						Label { text: "Presence: " + silverBrain.presencePenalty.toFixed(2); color: palette.text }
						Slider {
							Layout.fillWidth: true
							from: 0; to: 2; stepSize: 0.05
							value: silverBrain.presencePenalty
							onMoved: silverBrain.presencePenalty = value
						}

						Label { text: "Frequency: " + silverBrain.frequencyPenalty.toFixed(2); color:  palette.text }
						Slider {
							Layout.fillWidth: true
							from: 0; to: 2; stepSize: 0.05
							value: silverBrain.frequencyPenalty
							onMoved: silverBrain.frequencyPenalty = value
						}
					}
				}
					
				// ── Группа 4: История чата ──────────────────────────
				GroupBox {
					title: "Chat history"
					Layout.fillWidth: true
					contentItem: ColumnLayout {
						spacing: 6

						RowLayout {
							Layout.fillWidth: true
							Button {
								Layout.fillWidth: true
								text: "Save"
								enabled: !silverBrain.busy
								onClicked: saveDialog.open()
							}
							Button {
								Layout.fillWidth: true
								text: "Load"
								enabled: !silverBrain.busy && !silverBrain.loading
								onClicked: loadDialog.open()
							}
							Button {
								Layout.fillWidth: true
								text: "Clear"
								enabled: !silverBrain.busy && !silverBrain.loading
								onClicked: {
									chatModel.clear()
									silverBrain.clearHistory()
								}
							}
						}						
					}
				}
				// ── Группа 5: Инструменты ───────────────────────────────────
				GroupBox {
					title: "Tools"
					Layout.fillWidth: true
					contentItem: ColumnLayout {
						spacing: 6

						Button {
							Layout.fillWidth: true
							text: qsTr("Web")
							enabled: !silverBrain.busy && !silverBrain.loading
							onClicked: {
								if (!webSettingsLoader.active)
									webSettingsLoader.active = true
								showWebSettings = true
							}
						}
					}
				}
				// -- Группа 6: Внешний вид
				GroupBox {
					title: "Appearance"
					Layout.fillWidth: true
					contentItem: ColumnLayout {
						spacing: 6
						ComboBox {
								model: ["Auto", "Light", "Dark"]
								currentIndex: appSettings.themeMode // 0=авто, 1=светлая, 2=тёмная
								onCurrentIndexChanged: {
										appSettings.themeMode = currentIndex
										if (currentIndex === 0) {
												Theme.dark = systemTheme.isDark
										} else {
												Theme.dark = (currentIndex === 2)
										}
								}
						}
					}
				}

//				Item { Layout.fillHeight: true }   // распорка прижимает всё вверх
			}
		}


			// Разделитель
			Rectangle { Layout.preferredWidth: 1; Layout.fillHeight: true; color: Theme.separatorColor }

			// ================= Чат интерфейс =================
			ColumnLayout {
					Layout.fillWidth: true
					Layout.fillHeight: true
					spacing: 6

/*					ListView {
							id: chatList
							Layout.fillWidth: true
							Layout.fillHeight: true   // занимает всё, что осталось
							clip: true
							model: chatModel
							delegate: ChatBubble {}
					}
*/
					RowLayout {
									Layout.fillWidth: true

									TextField {
											id: modelPathField
											Layout.fillWidth: true
											placeholderText: "Name of GGUF-model..."
									}

									Button {
											text: "Load model"
											onClicked: {
													if (silverBrain.busy || silverBrain.loading) {
															console.log("Engine busy or loading")
															return
													}
													modelFileDialog.open()
											}
											enabled: !silverBrain.busy && !silverBrain.loading
									}

									Label { 
											id: statusLabel; 
											color: statusLabel.text.startsWith("Error")   ? Theme.dangerColor
															: statusLabel.text.startsWith("Loading...") ? Theme.accentColor
															: Theme.successColor
									}
							}

							ProgressBar {
									id: loadBar
									visible: silverBrain.loading
									Layout.fillWidth: true
									Layout.preferredHeight: 4
									from: 0
									to: 1
									value: silverBrain.loadProgress
									indeterminate: silverBrain.embeddingLoading
									background: null                    // убираем подложку и её отступы
									contentItem: Item {
											Rectangle {
													width: loadBar.visualPosition * parent.width
													height: parent.height
													radius: 2
													color: Theme.accentColor
											}
									}
							}
							ProgressBar {
									id: promptBar
									visible: false
									Layout.fillWidth: true
									Layout.preferredHeight: 4
									from: 0
									to: 100
									background: null
									indeterminate: true
									contentItem: Item {
											Rectangle {
													width: promptBar.visualPosition * parent.width
													height: parent.height
													radius: 2
													color: Theme.accentColor
											}
									}
							}
							Label {
									id: generationStats
									// Показываем только когда модель занята генерацией (но не загрузкой)
									visible: !silverBrain.loading 
									Layout.fillWidth: true
									horizontalAlignment: Text.AlignHCenter
									font.pixelSize: 12
									font.italic: true
									color: Theme.accentColor // Синий цвет активности
									
									// Внутренние свойства для хранения последних значений
									property int currentTokens: 0
									property int currentFree: 0
									property string currentSpeed: "0.0"
									property string currentStatus: "🟢 Ready" //"💭 Thinking..." 
									
									// Формируем живую строку
									text: currentStatus + " | Generated: " + currentTokens + 
											" tok. | Free: " + currentFree + 
											" | Speed: " + currentSpeed + " t/s"
							}


							ListView {
									id: chatList
									Layout.fillWidth: true
									Layout.fillHeight: true
									anchors.margins: 16
									model: chatModel  
									clip: true
									spacing: 8
									

									delegate: Loader {
											required property var model
											width: chatList.width - 32
											sourceComponent: model.role === "stats" ? statsRow : bubble
											Component {
													id: bubble
													ChatBubble {
															width: parent.width
															visible: model.role !== "stats"
															isUser: model.role === "user"
															messageText: model.text
															reasoningText: model.reasoning
															imageSource: model.image || ""
													}
											}
											Component {
													id: stats
													Label {
															visible: model.role === "stats"
															width: parent.width
															text: model.text
															horizontalAlignment: Text.AlignHCenter
															font.pixelSize: 11; font.italic: true; color: palette.text //"#6b7280"
															wrapMode: Text.WrapAnywhere
													}                            
											}
											Component {
													id: statsRow
													Rectangle {
															width: parent.width
															height: statsLabel.implicitHeight + 16
															color: "transparent" // Или "#f3f4f6" для легкой подложки
															
															Label {
																	id: statsLabel
																	anchors.top: parent.top
																	anchors.topMargin: 8
																	anchors.horizontalCenter: parent.horizontalCenter
																	width: parent.width - 32
																	horizontalAlignment: Text.AlignHCenter
																	font.pixelSize: 11
																	font.italic: true       // Курсив отличает от текста модели
													//				color: "#6b7280"        // Нейтральный серый цвет
																	text: model.text
																	wrapMode: Text.WrapAnywhere
															}
													}
											}
									}

									// Автопрокрутка вниз при новых токенах
									onCountChanged: positionViewAtEnd()

									ScrollIndicator.vertical: ScrollIndicator {}
							}

							RowLayout {
									

									TextArea {
											id: inputField
											wrapMode: TextArea.Wrap
											Layout.fillWidth: true
											Layout.maximumHeight: 160  
											placeholderTextColor: Theme.disabledTextColor
											color: Theme.textColor
											background: Rectangle {
													radius: 6
													color: Theme.baseColor
													border.color: Theme.separatorColor
													border.width: 1
											}
											
											enabled: !silverBrain.busy && !silverBrain.loading
											placeholderText: "Type your message..."
												// Отправка — Cmd+Enter / Ctrl+Enter или кнопкой
											Keys.onPressed: (event) => {
													if ((event.key === Qt.Key_Return || event.key === Qt.Key_Enter) &&
															(event.modifiers & (Qt.MetaModifier | Qt.ControlModifier))) {
															sendMessage()
															event.accepted = true
													}
											}                      
									}
									Button {
											text: "📎"
											Layout.fillWidth: false
											Layout.preferredWidth: 40
											Layout.minimumWidth: 40
											Layout.maximumWidth: 40
											enabled: !silverBrain.busy && !silverBrain.loading
											onClicked: attachDialog.open()
									}
									Label {
											text: {
													if (!silverBrain.imagePath || silverBrain.imagePath === "") return ""
													var parts = silverBrain.imagePath.split("/")
													return "🖼 " + parts[parts.length - 1]
											}
											visible: text !== ""
											//color: "#2f6feb"
											MouseArea { anchors.fill: parent; onClicked: silverBrain.imagePath = "" }
									}     
									Button {
											id: startButton
											Layout.fillWidth: false
											Layout.preferredWidth: 88
											Layout.minimumWidth: 88
											Layout.maximumWidth: 88
											text: "Start"
											
											background: Rectangle {
																		radius: 6
																		color: parent.enabled ? (parent.pressed ? Theme.accentPressedColor
																					: parent.hovered ? Theme.accentHoverColor
																					: Theme.accentColor)
																				: Theme.disabledButtonColor
																	}
											contentItem: Text {
													text: startButton.text
													color: startButton.enabled ? Theme.accentTextOn : Theme.disabledTextColor
													horizontalAlignment: Text.AlignHCenter
													verticalAlignment: Text.AlignVCenter
											}
															
											enabled: !silverBrain.busy && !silverBrain.loading
											onClicked: sendMessage()
									}
									Button {
											id: stopButton
											text: "Stop"
											Layout.fillWidth: false
											Layout.preferredWidth: 88
											Layout.minimumWidth: 88
											Layout.maximumWidth: 88
											enabled: silverBrain.busy
											onClicked: silverBrain.stopGeneration()

											background: Rectangle {
													radius: 6
													color: stopButton.enabled ? (stopButton.pressed ? Theme.dangerPressedColor
																											: stopButton.hovered ? Theme.dangerHoverColor
																											: Theme.dangerColor)
																										: Theme.disabledButtonColor
													border.color: Theme.separatorColor     // контур виден и в disabled
													border.width: 1																										
											}
											contentItem: Text {
													text: stopButton.text
													color: stopButton.enabled ? Theme.dangerTextOn : Theme.disabledTextColor
													horizontalAlignment: Text.AlignHCenter
													verticalAlignment: Text.AlignVCenter
											}
									}
							}
					}
			}

    Connections {
        target: silverBrain
        function onLoadProgressChanged() {
            if (silverBrain.loading)
                statusLabel.text = "Model loading...: " +
                    Math.round(silverBrain.loadProgress * 100) + "%"
        }

        function onModelLoaded(ok, error) {
            statusLabel.text = ok ? "Model loaded" : ("Error: " + error)
        }
        function onTokenReceived(piece) {
            // Дописываем в последнее сообщение (пустое, созданное в sendMessage)
						if (streamTargetIndex >= 0)
							chatModel.appendTo(streamTargetIndex, piece)
//            	chatModel.appendToLast(piece)
            generationStats.currentStatus = "Generating answer..."
        }
        function onReasoningReceived(piece) {
            // Дописываем в последнее сообщение (пустое, созданное в sendMessage)
						if (streamTargetIndex >= 0)
								chatModel.appendReasoningTo(streamTargetIndex, piece)
            generationStats.currentStatus = "🧠 Thinking..."
        }
        function onTokensGenerated(count) {
            generationStats.currentTokens = count
        }
        function onGenerationFinished(fullText) {
            promptBar.visible = false
            promptBar.value = 0
            // Очищаем статистику после завершения
            generationStats.currentTokens = 0
            generationStats.currentSpeed = "0.0"
						generationStats.currentStatus = "🟢 Ready"
						streamTargetIndex = -1   // стрим закончен, якорь больше не живёт
            chatModel.finishStreaming()
        }
        function onGenerationError(message) {
            chatModel.finishStreaming()
            chatModel.appendToLast("[Error] " + message)
            promptBar.visible = false
            promptBar.value = 0
            generationStats.currentTokens = 0
            
        }
        function onHistoryRestored(msgs) {
            chatModel.clear()
            for (var i = 0; i < msgs.length; i++)
                chatModel.addMessage(msgs[i].role, msgs[i].text)
        }
        function onPromptProgress(p) {
            promptBar.visible = true
            promptBar.value = p
            generationStats.currentStatus = "📥 Processing prompt..." + (isFinite(silverBrain.promptProgress) ? Math.round(silverBrain.promptProgress) : 0) + "%"
        }
        function onGenSpeed(tps) {
           // liveStats.text = "Speed: " + Number(tps).toFixed(1) + " t/s"
           generationStats.currentSpeed = Number(tps).toFixed(1)
        }
        function onContextFree(cells) {
            // freeLabel.text = "Free context: " + cells + " t."
            generationStats.currentFree = cells
        }
        function onStatsAppended(line) {
						generationStats.currentStatus = line  
            chatModel.addMessage("stats", line)
// Если статистику хочется видеть в ленте как сейчас — можно оставить addMessage("stats", ...), но тогда она обязана идти после привязки якоря, а якорь должен быть по id, а не по индексу (индекс сдвигается при вставках). Если модель даёт стабильный id сообщения — храните его.
        }

        function onHistorySaved(ok) {
            statusLabel.text = ok ? qsTr("History is saved") : qsTr("Saving error");
        }
        function onHistoryLoaded(ok) {
            statusLabel.text = ok ? qsTr("History is loaded")
                                  : qsTr("Loading error")
        }
        function onAddAssistantBubble() {
            // Закрываем предыдущий пузырь (если он ещё стримится)
            chatModel.finishStreaming()
            // Создаём новый пустой пузырь assistant
            chatModel.addMessage("assistant", "")
            chatModel.markStreaming()
        }
				function onGenerationStarted() {
						streamTargetIndex = chatModel.lastMessageIndex()
				}

    }

    Connections {
        target: embeddingEngine
        function onModelLoaded(ok, error) {
            statusLabel.text = ok ? "Embedding model loaded" : ("Ошибка: " + error)
            if (indexAfterEmbeddingLoad) {
                indexAfterEmbeddingLoad = false
                if (ok)
                    projectFolderDialog.open()
            }
        }
    }
		Connections {
        target: systemTheme
        function onThemeChanged() {
            if (appSettings.themeMode === 0) {
                Theme.dark = systemTheme.isDark
            }
        }
    }
		Connections {
				target: silverBrain
				function onLiveStats(tokens, speed, free) {
						generationStats.currentTokens = tokens
						generationStats.currentSpeed = speed.toFixed(1)
						generationStats.currentFree = free
				}
		}
}

